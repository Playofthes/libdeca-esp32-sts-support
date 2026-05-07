# This is for using libdeca as a component in ESP-IDF
idf_component_register(SRCS dwhw.c dwmac.c dwmac_irq.c dwphy.c dwtime.c ranging.c
                            platform/esp-idf/dwmac_task.c blink.c sync.c dwproto.c
                            mac802154.c dwutil.c dwtest.c
                       INCLUDE_DIRS "."
                       REQUIRES dw3000-decadriver-source freertos)
