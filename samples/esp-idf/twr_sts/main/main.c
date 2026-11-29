/*
 * TWR with STS (Scrambled Timestamp Sequence) - test for two boards
 *
 * One board is the responder (0x0001), the other one the initiator (0x0002),
 * see "TWR STS Test" in menuconfig. The initiator measures the distance
 * periodically and prints statistics; the responder logs every measurement it
 * answered.
 *
 * The STS key is hardcoded and only meant for testing.
 */

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "dw3000_hw.h"
#include "dwhw.h"
#include "dwmac.h"
#include "dwphy.h"
#include "dwproto.h"
#include "ranging.h"

#include "log.h"

#define PANID		   0xdeca
#define ADDR_RESPONDER 0x0001
#define ADDR_INITIATOR 0x0002
#define TWR_PROC_DELAY 10000 /* us, long preamble needs a long delay */
#define TWR_WAIT_MS	   2000	 /* upper limit for one measurement incl. retries */

#if CONFIG_TWR_STS_ROLE_RESPONDER
#define MY_ADDR	  ADDR_RESPONDER
#define ROLE_NAME "responder"
#else
#define MY_ADDR	  ADDR_INITIATOR
#define ROLE_NAME "initiator"
#endif

static const char* LOG_TAG = "TWR_STS";

#if !CONFIG_TWR_STS_MODE_OFF
/* TEST ONLY: fixed AES-128 key and IV. A real application derives both per
 * session from a negotiated secret. */
static const uint8_t test_sts_key[16] = {
	0x14, 0x14, 0x86, 0x74, 0xd1, 0xd3, 0x36, 0xaa,
	0xf8, 0x60, 0x50, 0xa8, 0x14, 0xeb, 0x22, 0x0f,
};
static const uint8_t test_sts_iv[16] = {
	0x1f, 0x9a, 0x3d, 0xe4, 0xd3, 0x7e, 0xc3, 0xca,
	0xc4, 0xe5, 0xff, 0x00, 0x00, 0x00, 0x00, 0x01,
};
#endif

/* statistics (written from DWTASK context) */
static struct {
	uint32_t total;
	uint32_t ok;
	uint32_t failed;
	uint32_t dist_min;
	uint32_t dist_max;
	uint64_t dist_sum;
} stats;

static SemaphoreHandle_t done_sem;
static volatile uint16_t last_dist;

static void stats_reset(void)
{
	memset(&stats, 0, sizeof(stats));
	stats.dist_min = UINT32_MAX;
}

static void stats_print(void)
{
	if (stats.ok > 0) {
		LOG_INF("Stats: %" PRIu32 " measurements, %" PRIu32 " ok, %" PRIu32
				" failed | distance min %" PRIu32 " / avg %" PRIu32
				" / max %" PRIu32 " cm",
				stats.total, stats.ok, stats.failed, stats.dist_min,
				(uint32_t)(stats.dist_sum / stats.ok), stats.dist_max);
	} else {
		LOG_INF("Stats: %" PRIu32 " measurements, 0 ok, %" PRIu32 " failed",
				stats.total, stats.failed);
	}
	/* includes the STS error counter (STSE) */
	dwmac_print_event_counters();
}

/* called in DWTASK context: only store values */
static void twr_done_cb(uint64_t src, uint64_t dst, uint16_t dist, uint16_t num)
{
	stats.total++;
	if (dist == TWR_FAILED_VALUE || dist == TWR_OK_VALUE) {
		stats.failed++;
	} else {
		stats.ok++;
		stats.dist_sum += dist;
		if (dist < stats.dist_min) {
			stats.dist_min = dist;
		}
		if (dist > stats.dist_max) {
			stats.dist_max = dist;
		}
	}
	last_dist = dist;

#if CONFIG_TWR_STS_ROLE_RESPONDER
	if (dist == TWR_FAILED_VALUE) {
		LOG_WARN("#%u from %04X: rejected", num, (uint16_t)src);
	} else {
		LOG_INF("#%u from %04X: %u cm", num, (uint16_t)src, dist);
	}
	if (stats.total % CONFIG_TWR_STS_STATS_EVERY == 0) {
		stats_print();
	}
#else
	xSemaphoreGive(done_sem);
#endif
}

static void sts_setup(void)
{
#if CONFIG_TWR_STS_MODE_OFF
	LOG_INF("STS off (reference measurement)");
#else
	uint8_t key[16];
	memcpy(key, test_sts_key, sizeof(key));
#if CONFIG_TWR_STS_MODE_WRONG_KEY
	key[0] ^= 0x01;
	LOG_WARN("STS with WRONG key (negative test): no valid distance expected");
#endif
	twr_configure_sts(key, test_sts_iv);
	memset(key, 0, sizeof(key));
#endif
}

#if !CONFIG_TWR_STS_ROLE_RESPONDER
static void initiator_loop(void)
{
	for (;;) {
		xSemaphoreTake(done_sem, 0); /* drop a stale result */

		if (!twr_start(ADDR_RESPONDER)) {
			LOG_ERR("twr_start failed");
		} else if (xSemaphoreTake(done_sem, pdMS_TO_TICKS(TWR_WAIT_MS))
				   != pdTRUE) {
			LOG_ERR("No result within %d ms", TWR_WAIT_MS);
			twr_cancel();
			stats.total++;
			stats.failed++;
		} else if (last_dist == TWR_FAILED_VALUE) {
			LOG_WARN("#%u: failed", twr_get_cnum());
		} else {
			LOG_INF("#%u: %u cm", twr_get_cnum(), last_dist);
		}

		if (stats.total > 0 && stats.total % CONFIG_TWR_STS_STATS_EVERY == 0) {
			stats_print();
		}

		vTaskDelay(pdMS_TO_TICKS(CONFIG_TWR_STS_INTERVAL_MS));
	}
}
#endif

void app_main(void)
{
	LOG_INF("libdeca TWR STS test, role: " ROLE_NAME " (0x%04X)", MY_ADDR);

	done_sem = xSemaphoreCreateBinary();
	stats_reset();

	/* decadriver */
	if (dw3000_hw_init() != 0) {
		LOG_ERR("DW3000 not found - check wiring/pins");
		return;
	}
	dw3000_hw_reset();

	/* libdeca */
	if (!dwhw_init()) {
		LOG_ERR("dwhw_init failed");
		return;
	}
	dwphy_config();
	dwphy_set_antenna_delay(DWPHY_ANTENNA_DELAY);
	dw3000_hw_init_interrupt();
	dwmac_init(PANID, MY_ADDR, dwprot_rx_handler, NULL, NULL);
	dwmac_set_frame_filter();

	twr_init(TWR_PROC_DELAY, true);
	twr_set_observer(twr_done_cb);

	sts_setup();

#if CONFIG_TWR_STS_ROLE_RESPONDER
	/* Continuous RX; dwprot_rx_handler answers the TWR messages.
	 * With STS active, dwmac_set_rx_reenable loads the IV of the IDLE slot. */
	LOG_INF("Responder waiting for POLL");
	dwmac_set_rx_reenable(true);
#else
	initiator_loop();
#endif
}
