/*
 * libdeca - UWB Library for Qorvo/Decawave DW3000
 *
 * Copyright (C) 2016 - 2024 Bruno Randolf (br@einfach.org)
 *
 * This source code is licensed under the GNU Lesser General Public License,
 * Version 3. See the file LICENSE.txt for more details.
 */

#ifndef DECA_RANGING
#define DECA_RANGING

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "dwmac.h"

/** TWR_PROCESSING_DELAY: the processing delay may need to be increased for
 * different processor and IRQ handling speeds */
#define TWR_PROCESSING_DELAY 600 /* us */
#define TWR_FAILED_VALUE	 UINT16_MAX
#define TWR_OK_VALUE		 (UINT16_MAX - 1)
#define TWR_MSG_GROUP		 0x20

typedef void (*twr_cb_t)(uint64_t src, uint64_t dst, uint16_t dist,
						 uint16_t num);

/** Initialize TWR with processing delay */
void twr_init(uint32_t processing_delay_us, bool send_report);
/** Start DS-TWR (Double Sided - Two Way Ranging) bsequence to ancor */
bool twr_start(uint64_t dst);
/** Start SS-TWR (Single Sided - Two Way Ranging) sequence to ancor */
bool twr_start_ss(uint64_t dst);
bool twr_in_progress(void);
void twr_cancel(void);
void twr_set_observer(twr_cb_t cb);

/**
 * FINAL observer: delivers the two time values (round, delay) of a FINAL
 * frame - on the initiator side for every FINAL sent, on the responder side
 * for every FINAL received that is used to calculate the distance.
 * The values are unprotected in the UWB payload (CRC only); the application
 * can use this to cross-check them over a second, authenticated channel.
 * Called in DWTASK context, time critical: only store the values. */
typedef void (*twr_final_cb_t)(uint32_t round, uint32_t delay);
void twr_set_final_observer(twr_final_cb_t cb);

uint16_t twr_get_cnum(void);
uint64_t twr_get_source_mac(void);

void twr_handle_message(const struct rxbuf* rx);
double twr_distance_calculation_dtu(uint32_t poll_rx_ts, uint32_t resp_tx_ts,
									uint32_t final_rx_ts, uint32_t Ra,
									uint32_t Da);

uint16_t twr_get_pto(void);

/**
 * twr_configure_sts() - enable STS (Scrambled Timestamp Sequence) for ranging.
 *
 * Switches the DW3000 to STS mode 1 (SP1) and loads the session specific
 * AES-128 key and IV. Must be called on BOTH devices with identical key/IV
 * before the first TWR frame.
 *
 * key16: 16 byte AES-128 key
 * iv16:  16 byte initialization vector */
void twr_configure_sts(const uint8_t* key16, const uint8_t* iv16);

/**
 * twr_disable_sts() - disable STS and return to normal mode.
 *
 * Switches the DW3000 back to STS mode OFF (SP0).
 * Safe to call multiple times (no-op if STS is not active). */
void twr_disable_sts(void);

/**
 * twr_sts_active() - true while STS is active for ranging.
 *
 * The state lives in the dwmac layer (dwmac_sts_active()). It reloads the STS
 * IV before EVERY frame (TX and RX), with its own counter slot per frame type
 * (POLL, RESPONSE, FINAL, REPORT). This keeps the STS counters of both devices
 * in sync and gives every frame of a measurement a different STS sequence. */
bool twr_sts_active(void);

#endif
