/*
 * libdeca - UWB Library for Qorvo/Decawave DW3000
 *
 * Copyright (C) 2016 - 2024 Bruno Randolf (br@einfach.org)
 *
 * This source code is licensed under the GNU Lesser General Public License,
 * Version 3. See the file LICENSE.txt for more details.
 */

#include <string.h>

#include <deca_device_api.h>
#include <deca_version.h>

#include "dwmac.h"
#include "dwproto.h" /* dwprot_get_func(), DWMAC_PROTO_MSG_MASK */
#include "dwtime.h"
#include "log.h"
#include "mac802154.h"
#include "ranging.h" /* twr_sts_active() für STS-IV-Reload pro Frame */
#include "platform/dwmac_task.h"

extern struct rxbuf rx_buffer;
extern struct txbuf* current_tx;
extern bool rx_reenable;

#ifndef __ZEPHYR__
static const char* LOG_TAG = "DECA";
#endif
static uint32_t tx_done_cnt = 0;

/*** all these functions are called from dwt_isr() in interrupt context ***/

void dwmac_irq_rx_ok_cb(const dwt_cb_data_t* status)
{
	DBG_UWB_IRQ("*** RX 0x%" PRIx32 " flags 0x%x", status->status,
				status->rx_flags);

	struct rxbuf* rx = &rx_buffer;

#if CONFIG_DECA_DEBUG_IRQ_TIME
	rx->ts_irq_start = dw_get_systime();
#endif

	if (current_tx != NULL && current_tx->pto != 0) {
		/* sometimes PTO triggers even though we just received a frame.
		 * this seems to happen when PTO is quite small, to avoid this
		 * we disable it here */
		dwt_setpreambledetecttimeout(0);
	}

	if (status->datalength > DWMAC_RXBUF_LEN) {
		LOG_ERR_IRQ("Received frame too large");
		if (rx_reenable) {
			dwt_rxenable(DWT_START_RX_IMMEDIATE);
		}
		return;
	}

	rx->len = status->datalength;
	rx->ts = dw_get_rx_timestamp();

	if (!(status->rx_flags & DWT_CB_DATA_RX_FLAG_ND)
		&& status->datalength > 0) {
		dwt_readrxdata(rx->buf, status->datalength, 0);
	}

	/* STS-Prüfung für die Ranging-Schicht festhalten: Qualitätsindex UND
	 * Status, wie in den Qorvo-Beispielen (ein Frame gilt nur, wenn beide gut
	 * sind). Hier im IRQ, weil der nächste Empfang die Register überschreibt.
	 * ranging.c verwirft damit POLL, RESPONSE und FINAL mit schlechtem STS —
	 * die Zeitstempel aller drei Frames gehen in die Distanz ein. */
	rx->sts_ok = true;
	rx->sts_qual = 0;
	rx->sts_stat = 0;
	if (twr_sts_active()) {
#if DRIVER_VERSION_HEX >= 0x080202
		int32_t qual_res = dwt_readstsquality(&rx->sts_qual, 0);
#else
		int32_t qual_res = dwt_readstsquality(&rx->sts_qual);
#endif
		int32_t stat_res = dwt_readstsstatus(&rx->sts_stat, 0);
		rx->sts_ok = qual_res >= 0 && stat_res == 0
					 && !(status->rx_flags & DWT_CB_DATA_RX_FLAG_CPER);
	}

	if (status->rx_flags & DWT_CB_DATA_RX_FLAG_CPER) {
		uint16_t stat;
		dwt_readstsstatus(&stat, 0);
		/* STS-Qualität ist nur für Ranging-Frames relevant — sie bestimmt die
		 * Genauigkeit der Timestamp. Datenframes (z.B. AUTH_RESULT), die wir im
		 * STS-Modus SP1 empfangen, nutzen die STS-Timestamp nicht; ihr Inhalt
		 * ist CRC-geschützt. Daher die Warnung nur für TWR-Frames ausgeben.
		 * (0x100 = "Peak growth rate warning" wird generell ignoriert.) */
		if ((stat & ~0x100)
			&& (dwprot_get_func(rx->buf) & DWMAC_PROTO_MSG_MASK) == TWR_MSG_GROUP) {
			LOG_ERR_IRQ("STS error STS_TOAST: %x", stat);
		}
		/* Behandelt wird der Fehler in ranging.c über rx->sts_ok. */
	} else if (status->rx_flags & DWT_CB_DATA_RX_FLAG_ND) {
		// TODO: STS can also be used with data frames
		int16_t stsq;
#if DRIVER_VERSION_HEX >= 0x080202
		int sts_ok = dwt_readstsquality(&stsq, 0);
#else
		int sts_ok = dwt_readstsquality(&stsq);
#endif
		if (!sts_ok) {
			LOG_ERR_IRQ("STS Qual not good %d", stsq);
			// TODO: handle error
		}
	}

#if CONFIG_DECA_USE_CARRIERINTEG
	rx->ci = dwt_readcarrierintegrator();
#endif

#if CONFIG_DECA_READ_RXDIAG
	dwt_readdiagnostics(&rx->diag);
#endif

	if (rx_reenable || rx->buf[0] & MAC154_FC_FRAME_PEND
		|| (current_tx != NULL && current_tx->resp_multi)) {
		if (twr_sts_active()) {
			dwt_configurestsloadiv();
		}
		dwt_rxenable(DWT_START_RX_IMMEDIATE);
	}

#if CONFIG_DECA_DEBUG_IRQ_TIME
	rx->ts_irq_end = dw_get_systime();
#endif

	dwtask_queue_event(DWEVT_RX, rx);
}

void dwmac_irq_rx_to_cb(const dwt_cb_data_t* dat)
{
	DBG_UWB_IRQ("*** RX TO 0x%" PRIx32, dat->status);

	/* reset timeout values to zero, if not they keep triggering */
#ifdef DRIVER_VERSION_HEX // >= 0x060007
	if (dat->status & DWT_INT_RXFTO_BIT_MASK) {
		dwt_setrxtimeout(0);
	}
	if (dat->status & DWT_INT_RXPTO_BIT_MASK) {
		dwt_setpreambledetecttimeout(0);
	}
#else // == 0x040000 decadriver
	if (dat->status & DWT_INT_RFTO) {
		dwt_setrxtimeout(0);
	}
	if (dat->status & DWT_INT_RXPTO) {
		dwt_setpreambledetecttimeout(0);
	}
#endif

	dwtask_queue_event(DWEVT_RX_TIMEOUT, &dat->status);

	if (rx_reenable || (current_tx != NULL && current_tx->resp_multi)) {
		if (twr_sts_active()) {
			dwt_configurestsloadiv();
		}
		dwt_rxenable(DWT_START_RX_IMMEDIATE);
	}
}

void dwmac_irq_err_cb(const dwt_cb_data_t* dat)
{
	DBG_UWB_IRQ("*** ERR 0x%x 0x%" PRIx32, dat->rx_flags, dat->status);

	if (rx_reenable || (current_tx != NULL && current_tx->resp_multi)) {
		if (twr_sts_active()) {
			dwt_configurestsloadiv();
		}
		dwt_rxenable(DWT_START_RX_IMMEDIATE);
	}

	dwtask_queue_event(DWEVT_ERR, &dat->status);

	/* in case we are waiting for a timeout, also queue a RX_TIMEOUT event (!)
	 * so the timeout handlers are called. */
	if (current_tx != NULL
		&& (current_tx->rx_timeout != 0 || current_tx->pto != 0)) {
		dwtask_queue_event(DWEVT_RX_TIMEOUT, &dat->status);
	}
}

void dwmac_irq_tx_done_cb(const dwt_cb_data_t* dat)
{
	DBG_UWB_IRQ("*** TX Done 0x%" PRIx32, dat->status);
	tx_done_cnt++;

	if (current_tx == NULL) {
		return;
	}

	/* Folgt nach diesem TX ein Hardware-Auto-RX (DWT_RESPONSE_EXPECTED wird in
	 * dwmac_tx_raw bei tx->resp ODER rx_reenable gesetzt)? Dann STS-IV jetzt
	 * laden, damit der Empfangsframe denselben Counter-Startwert nutzt wie der
	 * sendende Gegenpart. */
	if ((current_tx->resp || rx_reenable) && twr_sts_active()) {
		dwt_configurestsloadiv();
	}

	dwtask_queue_event(DWEVT_TX_DONE, NULL);
}

void dwmac_irq_spi_err_cb(const dwt_cb_data_t* dat)
{
	LOG_ERR_IRQ("*** SPI ERR");
}

void dwmac_irq_spi_rdy_cb(const dwt_cb_data_t* dat)
{
	LOG_INF_IRQ("*** SPI RDY");
	// dwt_write32bitreg(SYS_STATUS_ID, SYS_STATUS_SPIRDY_BIT_MASK);
}

uint32_t dwmac_get_tx_irq_cnt(void)
{
	return tx_done_cnt;
}
