# This is for using libdeca as a component in ESP-IDF
idf_component_register(SRCS dwhw.c dwmac.c dwmac_irq.c dwphy.c dwtime.c ranging.c
                            platform/esp-idf/dwmac_task.c blink.c sync.c dwproto.c
                            mac802154.c dwutil.c dwtest.c
                       INCLUDE_DIRS "." "platform/esp-idf" "platform"
                       PRIV_INCLUDE_DIRS "../dw3000-decadriver-source/platform/esp-idf/decadriver/priv"
                       REQUIRES decadriver freertos)
