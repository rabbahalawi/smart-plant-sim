#include "message_format.h"
#include <stdio.h>
#include <time.h>
#include "app_config.h"

#define CLOCK_VALID_AFTER 1735689600   /* 2025-01-01 UTC: earlier = clock not synced yet */

const char *soil_state_str(soil_state_t s)
{
    switch (s) {
    case SOIL_DRY:    return "DRY";
    case SOIL_NORMAL: return "NORMAL";
    case SOIL_WET:    return "WET";
    default:          return "UNKNOWN";
    }
}

static const char *event_label(event_type_t t)
{
    switch (t) {
    case EVT_INITIAL:  return "STATUS";
    case EVT_ALERT:    return "ALERT";
    case EVT_RECOVERY: return "RECOVERY";
    case EVT_TEST:     return "TEST";
    default:           return "INFO";
    }
}

static void format_time(const notify_event_t *ev, char *out, size_t n)
{
    if (ev->sample.timestamp >= CLOCK_VALID_AFTER) {
        struct tm tm_local;
        time_t t = ev->sample.timestamp;
        localtime_r(&t, &tm_local);
        strftime(out, n, "%Y-%m-%d %H:%M:%S %Z", &tm_local);
    } else {
        snprintf(out, n, "uptime %u s (clock not synced)", (unsigned)ev->sample.uptime_s);
    }
}

static void format_dht(const sensor_sample_t *s, char *temp, char *hum, size_t n)
{
    if (s->dht_valid) {
        snprintf(temp, n, "%.0f C", s->temp_c);
        snprintf(hum, n, "%.0f %%", s->hum_pct);
    } else {
        snprintf(temp, n, "N/A (sensor error)");
        snprintf(hum, n, "N/A (sensor error)");
    }
}

void msg_format_subject(const notify_event_t *ev, char *out, size_t n)
{
    snprintf(out, n, "[%s] %s: soil %s", PLANT_ID, event_label(ev->type), soil_state_str(ev->soil_state));
}

void msg_format_full(const notify_event_t *ev, char *out, size_t n)
{
    char temp[40], hum[40], when[56];
    format_dht(&ev->sample, temp, hum, sizeof temp);
    format_time(ev, when, sizeof when);
    snprintf(out, n,
             "[%s] %s - soil %s\n"
             "Reason: %s\n"
             "Soil moisture: %.0f %% (raw ADC %d)\n"
             "Temperature: %s\n"
             "Relative humidity: %s\n"
             "Time: %s\n"
             "Note: soil moisture is simulated with a potentiometer; temperature and humidity are from a DHT11.",
             PLANT_ID, event_label(ev->type), soil_state_str(ev->soil_state),
             ev->reason, ev->soil_pct, ev->sample.soil_raw, temp, hum, when);
}

void msg_format_short(const notify_event_t *ev, char *out, size_t n)
{
    char temp[40], hum[40], when[56];
    format_dht(&ev->sample, temp, hum, sizeof temp);
    format_time(ev, when, sizeof when);
    /* No links: X charges far more for posts containing URLs. The time makes each post unique,
     * because X rejects exact duplicate posts. */
    snprintf(out, n, "[%s] %s: soil %s (%.0f %%). Temp %s, RH %s. %s. %s (soil simulated)",
             PLANT_ID, event_label(ev->type), soil_state_str(ev->soil_state),
             ev->soil_pct, temp, hum, ev->reason, when);
}