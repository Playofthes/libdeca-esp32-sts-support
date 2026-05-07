#pragma once
#include "esp_log.h"

#define LOG_INF(fmt, ...) ESP_LOGI("DECA", fmt, ##__VA_ARGS__)
#define LOG_ERR(fmt, ...) ESP_LOGE("DECA", fmt, ##__VA_ARGS__)
#define LOG_WRN(fmt, ...) ESP_LOGW("DECA", fmt, ##__VA_ARGS__)
#define LOG_DBG(fmt, ...) ESP_LOGD("DECA", fmt, ##__VA_ARGS__)