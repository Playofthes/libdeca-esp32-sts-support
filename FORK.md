# Fork notes: STS support for libdeca

This fork of [br101/libdeca](https://github.com/br101/libdeca) adds STS
(Scrambled Timestamp Sequence) to two way ranging and changes some defaults
for longer range. It is based on upstream commit `8bcd079`
("dwtest: Fix non-Zephyr build").

* [What is different](#what-is-different)
* [Compatibility](#compatibility)
* [Using STS ranging](#using-sts-ranging)
* [How the STS handling works](#how-the-sts-handling-works)
* [Security notes](#security-notes)
* [Testing](#testing)


## What is different

### New features

| Area | Change |
|---|---|
| STS | TWR in STS mode 1 (SP1) with a session specific AES-128 key and IV: `twr_configure_sts()`, `twr_disable_sts()`, `twr_sts_active()` |
| STS | Every received frame carries its STS result in `struct rxbuf`: `sts_ok`, `sts_qual`, `sts_stat` |
| STS | POLL, RESPONSE and FINAL with a bad STS are rejected, no distance is reported for them |
| STS | Separate STS IV slot per TWR frame type, so the frames of one measurement use different STS sequences |
| TWR | `twr_set_final_observer()`: delivers the `round`/`delay` values of every FINAL, e.g. to cross-check them over an authenticated channel |
| TWR | `twr_get_pto()`: returns the preamble timeout used for TWR |
| Sample | [samples/esp-idf/twr_sts](samples/esp-idf/twr_sts): TWR with STS for two Makerfabs ESP32 UWB DW3000 boards |

### Changed defaults and behavior

| Area | Upstream | This fork |
|---|---|---|
| PHY channel | 9 | 5 |
| Preamble length / PAC | 64 / 8 | 2048 / 32 |
| Preamble code | 11 | 9 |
| Data rate | 6.8 Mbit/s | 850 kbit/s |
| STS length | 64 | 256 |
| SFD timeout | fixed value | calculated in `dwphy_config()` |
| TWR retries (`TWR_MAX_RETRY`) | 3 | 9 |
| Random retry delay (`TWR_RETRY_DELAY`) | up to 20 ms | up to 25 ms |
| Responder result callback | right after queueing the REPORT | after the REPORT has been transmitted |
| `DWMAC_RXBUF_LEN` | 70 bytes | 128 bytes |
| ESP-IDF DWTASK | priority 5, core 0 | priority 7, core 1 on multi-core chips |

The PHY settings trade airtime for range and robustness: one frame takes
about 2.3 ms instead of a few hundred microseconds.

### Fixes

* `dwmac_tx_raw()`: interrupts stayed disabled when `dwt_writetxdata()`
  failed (missing `decamutexoff()`).
* ESP-IDF component: removed a hardcoded decadriver include path that only
  worked with one specific directory layout.


## Compatibility

* **All devices must run this fork with the same PHY configuration.** Devices
  with the upstream defaults (channel 9, preamble 64) cannot talk to devices
  using this fork.
* **With STS, both devices must use the same fork version.** The IV slot
  scheme is part of the over-the-air behavior; older versions of this fork
  reload the same IV for every frame and do not interoperate.
* The existing API is unchanged. Without `twr_configure_sts()` ranging works
  as before (with the changed defaults above).
* To go back to the upstream PHY settings, change `config` in `dwphy.c` to
  channel 9, `DWT_PLEN_64`, `DWT_PAC8`, codes 11, `DWT_BR_6M8`,
  `DWT_STS_LEN_64`.
* Tested on ESP-IDF 5.5.4 with decadriver 08.02.02. Zephyr and the NRF SDK
  were not tested with the changes; the platform specific code for them was
  not modified.


## Using STS ranging

### 1. Add the library

For ESP-IDF, add the decadriver component and libdeca to the project
`CMakeLists.txt`. ESP-IDF names components after their directory, so they
must be called `decadriver` and `libdeca`:

```cmake
set(EXTRA_COMPONENT_DIRS
    components/dw3000-decadriver-source/platform/esp-idf/decadriver
    components/libdeca)
```

and require them in your component:

```cmake
idf_component_register(SRCS "main.c"
                       PRIV_REQUIRES decadriver libdeca)
```

### 2. Initialize

Initialization is the same as upstream. Because of the long frames, use a
larger TWR processing delay than the upstream default of 600 us, and the
**same value on both devices**:

```c
dw3000_hw_init();
dw3000_hw_reset();

dwhw_init();
dwphy_config();
dwphy_set_antenna_delay(DWPHY_ANTENNA_DELAY);
dw3000_hw_init_interrupt();
dwmac_init(PANID, MY_ADDR, dwprot_rx_handler, NULL, NULL);
dwmac_set_frame_filter();

twr_init(10000, true);           // 10 ms processing delay, send REPORT
twr_set_observer(twr_done_cb);
```

### 3. Enable STS and measure

Both devices configure the **same** 16 byte key and IV before the first TWR
frame:

```c
uint8_t key[16], iv[16];
derive_session_sts(session_secret, counter, key, iv);  // your own KDF

twr_configure_sts(key, iv);
// key and iv can be wiped now, libdeca keeps what it needs
```

Responder (answers ranging requests):

```c
dwmac_set_rx_reenable(true);     // continuous RX, loads the IDLE IV slot
```

Initiator:

```c
twr_start(RESPONDER_ADDR);       // result arrives in twr_done_cb()
```

When the session ends:

```c
twr_cancel();
twr_disable_sts();
```

### 4. Evaluate the result

The observer callback runs in DWTASK context; only store values there.

```c
static void twr_done_cb(uint64_t src, uint64_t dst, uint16_t dist,
                        uint16_t num)
{
    if (dist == TWR_FAILED_VALUE) {
        // no valid measurement (timeout, retries exhausted, or bad STS)
    } else {
        // dist in cm
    }
}
```

With STS active, a measurement only reports a distance if the STS check of
POLL, RESPONSE and FINAL passed:

| Frame with bad STS | Reaction |
|---|---|
| POLL (at responder) | dropped without answer, the initiator times out and retries |
| RESPONSE (at initiator) | the initiator starts a retry (after the random retry delay) |
| FINAL (at responder) | distance set to `TWR_FAILED_VALUE`, the REPORT carries this value |
| REPORT | not checked, it carries no timestamp |

Log messages like `Bad STS on POLL (quality 0, status 0x0044) - dropped`
show these cases. The DW3000 event counter `STSE`
(`dwmac_print_event_counters()`) counts STS errors.

### Cross-checking FINAL values (optional)

The `round` and `delay` values inside the FINAL frame are only CRC protected.
`twr_set_final_observer()` delivers them on both sides (initiator: every FINAL
sent, responder: every valid FINAL received), so an application can compare
them over its own authenticated channel:

```c
static void on_final(uint32_t round, uint32_t delay)
{
    // store and compare with the peer's values later
}

twr_set_final_observer(on_final);
```


## How the STS handling works

In STS mode 1 the DW3000 generates the STS from an AES-128 counter. The
counter keeps running between frames, so sender and receiver drift apart as
soon as one of them misses or sends a frame the other one does not see. This
fork therefore reloads the IV before **every** frame:

* before each TX in `dwmac_tx_raw()`,
* after each TX that is followed by a response window (TX-done IRQ),
* whenever RX is (re-)enabled.

Each frame type uses its own *slot*: the lower 32 bits of the IV (`iv0`) are
increased by `slot * 0x10000`.

| Slot | Frame |
|---|---|
| 0 (`DWMAC_STS_SLOT_IDLE`) | POLL, and every frame received in continuous RX |
| 1 | RESPONSE |
| 2 | FINAL |
| 3 | REPORT |

Both sides derive the slot from the frame type only, so no extra data is
exchanged. The sender of a frame also chooses the slot for the response it
expects (`dwmac_tx_set_sts_slots()`). Application data frames sent while STS
is active use slot 0; their content is protected by the CRC and their STS is
not evaluated.

The STS state lives in the MAC layer (`dwmac_sts_enable()`,
`dwmac_sts_disable()`, `dwmac_sts_active()`); the `twr_*_sts()` functions are
thin wrappers.


## Security notes

* **Derive key and IV per session** from a secret negotiated over an
  authenticated channel, and never reuse them across sessions. The fixed key
  in the sample is for testing only.
* **Retries reuse the STS sequences.** Internal TWR retries (up to 9) run with
  the same key, IV and slots, so an attacker who recorded the frames of one
  attempt knows the STS of the next attempt. If this matters for your threat
  model, keep retries low while STS is active and start each new attempt with
  a fresh key/IV on application level.
* The key is wiped from libdeca's memory right after it was written to the
  DW3000. The IV is kept in RAM while STS is active (it is not secret on its
  own) and cleared by `twr_disable_sts()`.
* A bad STS indicates a disturbed or manipulated measurement, but STS alone
  does not authenticate the peer. Authenticate the session separately.


## Testing

[samples/esp-idf/twr_sts](samples/esp-idf/twr_sts) runs TWR with STS between
two Makerfabs ESP32 UWB DW3000 boards and prints statistics. Its README
describes three tests:

1. **STS on:** almost all measurements ok, `STSE` stays at or near 0.
2. **STS off:** reference measurement, distances should match test 1.
3. **Wrong key on one board:** no valid distance at all, `STSE` increases.
   If distances still show up, the STS check is not working.
