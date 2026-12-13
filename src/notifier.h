#pragma once
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

void notifier_start(QueueHandle_t event_q);