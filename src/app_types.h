#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

/* Event-group bits shared between tasks */
#define APP_BIT_WIFI   (1 << 0)   /* Wi-Fi connected and has an IP */
#define APP_BIT_TIME   (1 << 1)   /* clock synchronized by SNTP */
#define APP_BIT_TEST   (1 << 2)   /* user pressed BOOT: send a test message */
extern EventGroupHandle_t g_app_events;

typedef enum { SOIL_UNKNOWN = 0, SOIL_DRY, SOIL_NORMAL, SOIL_WET, SOIL_STATE_COUNT } soil_state_t;
typedef enum { EVT_INITIAL = 0, EVT_ALERT, EVT_RECOVERY, EVT_TEST } event_type_t;

/* One reading. Copied BY VALUE through the queue, so no task shares a pointer. */
typedef struct {
    time_t   timestamp;     /* wall clock (small number until SNTP syncs) */
    uint32_t uptime_s;
    int      soil_raw;      /* averaged ADC value from the potentiometer (simulated soil) */
    bool     soil_valid;
    float    temp_c;        /* DHT11, whole degrees C */
    float    hum_pct;       /* DHT11, whole percent RH */
    bool     dht_valid;     /* false when the DHT11 read failed or was implausible */
} sensor_sample_t;

/* One notification request, produced by monitor_task, consumed by notifier_task. */
typedef struct {
    event_type_t    type;
    soil_state_t    soil_state;
    float           soil_pct;
    sensor_sample_t sample;
    char            reason[112];
} notify_event_t;