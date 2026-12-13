#pragma once
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "app_types.h"

esp_err_t sim_sensors_init(void);
esp_err_t sim_sensors_read(sensor_sample_t *out);
void sim_sensors_start(QueueHandle_t sample_q);