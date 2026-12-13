#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "app_types.h"

float monitor_soil_raw_to_percent(int raw);
soil_state_t monitor_classify(soil_state_t current, float pct);   /* pure logic: unit-testable */
void monitor_start(QueueHandle_t sample_q, QueueHandle_t event_q);