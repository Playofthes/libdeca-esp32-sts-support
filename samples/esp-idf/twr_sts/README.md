# TWR with STS example for ESP-IDF

Double sided two way ranging (DS-TWR) secured with STS (Scrambled Timestamp
Sequence, mode SP1) between two **Makerfabs ESP32 UWB DW3000** boards
(ESP32-WROOM-32 + Qorvo DWM3000). Built and tested with ESP-IDF 5.5.4.

* The **responder** (address `0x0001`) listens continuously and answers.
* The **initiator** (address `0x0002`) measures periodically and prints
  statistics every 20 measurements (ok/failed, min/avg/max distance, DW3000
  event counters including the STS error counter `STSE`).

Both boards use a fixed test key and IV (`test_sts_key` / `test_sts_iv` in
`main/main.c`). **Do not use them in a real application**: derive key and IV
per session from a negotiated secret instead.

Every TWR frame type (POLL, RESPONSE, FINAL, REPORT) uses its own STS IV slot
(see `dwmac.h`), so both boards must run the same libdeca version.


## Dependencies

libdeca is taken from this repository (three directories above the sample;
the repository directory must be named `libdeca`). The decadriver is expected
in `components/dw3000-decadriver-source`:

    mkdir -p components
    git clone https://github.com/br101/dw3000-decadriver-source components/dw3000-decadriver-source

Alternatively point to an existing checkout:

    export DECADRIVER_DIR=/path/to/dw3000-decadriver-source

The path is stored in the CMake cache of the build directory, so the variable
is only needed for the first build in each build directory.


## Building and flashing

The role is selected with an sdkconfig overlay. Use separate build
directories, so both roles can be built side by side:

    # Board 1: responder
    idf.py -B build_resp -D SDKCONFIG=build_resp/sdkconfig \
        -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.responder" \
        -p /dev/ttyUSB0 build flash monitor

    # Board 2: initiator
    idf.py -B build_init -D SDKCONFIG=build_init/sdkconfig \
        -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.initiator" \
        -p /dev/ttyUSB1 build flash monitor

Further options (STS mode, interval, statistics) are in
`idf.py -B build_xxx menuconfig` under **TWR STS Test**.


## Test plan

1. **STS on (default):** both boards with `STS on`. Expected: almost all
   measurements ok, plausible distances, `STSE` stays at or near 0.
2. **Reference without STS:** set `STS off` on both boards. The distances
   should match test 1 within a few centimeters.
3. **Negative test:** set `STS on, but with a wrong key` on ONE board only.
   Expected: no valid distance at all, "Bad STS on ..." messages in the log
   and `STSE` increasing. If distances still show up here, the STS check is
   not working.
