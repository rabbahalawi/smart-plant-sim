#pragma once
#include "esp_err.h"

esp_err_t dht11_init(void);
/* Returns ESP_OK, ESP_ERR_TIMEOUT (no/partial answer), ESP_ERR_INVALID_CRC (bad checksum),
 * or ESP_ERR_INVALID_RESPONSE (value outside the plausible range). */
esp_err_t dht11_read(float *temp_c, float *hum_pct);