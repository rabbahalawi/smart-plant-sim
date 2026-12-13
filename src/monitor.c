#include "monitor.h"
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "app_config.h"
#include "message_format.h"

static const char *TAG = "monitor";

static QueueHandle_t s_sample_q;
static QueueHandle_t s_event_q;

/* Calibrated conversion. DRY raw -> 0 %, WET raw -> 100 % (higher raw = drier). */
float monitor_soil_raw_to_percent(int raw)
{
    float pct = ((float)(SOIL_RAW_DRY - raw) * 100.0f) / (float)(SOIL_RAW_DRY - SOIL_RAW_WET);
    if (pct < 0.0f)   pct = 0.0f;
    if (pct > 100.0f) pct = 100.0f;
    return pct;
}

/* Hysteresis: once DRY you must reach 35 % to leave; once WET you must fall to 65 %.
 * This prevents flapping when the value hovers near a threshold. */
soil_state_t monitor_classify(soil_state_t current, float pct)
{
    if (current == SOIL_DRY && pct < SOIL_DRY_EXIT_PCT) return SOIL_DRY;
    if (current == SOIL_WET && pct > SOIL_WET_EXIT_PCT) return SOIL_WET;

    if (pct < SOIL_DRY_ENTER_PCT) return SOIL_DRY;
    if (pct > SOIL_WET_ENTER_PCT) return SOIL_WET;
    return SOIL_NORMAL;
}

static void emit_event(event_type_t type, soil_state_t state, float pct,
                       const sensor_sample_t *s, const char *reason)
{
    notify_event_t ev;
    memset(&ev, 0, sizeof ev);
    ev.type       = type;
    ev.soil_state = state;
    ev.soil_pct   = pct;
    ev.sample     = *s;
    strlcpy(ev.reason, reason, sizeof ev.reason);

    if (xQueueSend(s_event_q, &ev, 0) != pdTRUE) {
        ESP_LOGE(TAG, "Event queue full - event dropped");
    } else {
        ESP_LOGI(TAG, "Event queued: type=%d soil=%s", (int)type, soil_state_str(state));
    }
}

static void monitor_task(void *arg)
{
    (void)arg;
    soil_state_t confirmed = SOIL_UNKNOWN;     /* the state we have told the user about */
    soil_state_t pending   = SOIL_UNKNOWN;     /* a new state being confirmed */
    int pending_count      = 0;
    bool alert_outstanding = false;            /* true after a DRY/WET message was sent */
    int64_t last_alert_ms[SOIL_STATE_COUNT];
    for (int i = 0; i < SOIL_STATE_COUNT; i++) last_alert_ms[i] = -1;

    sensor_sample_t s;
    char reason[112];

    for (;;) {
        /* Block until a sample arrives. If none comes for 3 periods the data is stale. */
        if (xQueueReceive(s_sample_q, &s, pdMS_TO_TICKS(SENSOR_PERIOD_MS * 3)) != pdTRUE) {
            ESP_LOGE(TAG, "No sensor sample for %d ms - data is STALE, nothing is reported",
                     SENSOR_PERIOD_MS * 3);
            pending = SOIL_UNKNOWN;
            pending_count = 0;
            continue;
        }
        bool test_requested = (xEventGroupClearBits(g_app_events, APP_BIT_TEST) & APP_BIT_TEST) != 0;

        if (!s.soil_valid) {
            ESP_LOGW(TAG, "INVALID soil reading (raw=%d) - ignored, confirmation restarted", s.soil_raw);
            pending = SOIL_UNKNOWN;
            pending_count = 0;
            if (test_requested) ESP_LOGW(TAG, "Test message skipped: soil reading is invalid");
            continue;
        }
        if (!s.dht_valid) {
            ESP_LOGW(TAG, "INVALID temperature/humidity reading - will be shown as N/A");
        }

        float pct = monitor_soil_raw_to_percent(s.soil_raw);
        soil_state_t candidate = monitor_classify(confirmed, pct);

        if (candidate == confirmed) {
            pending = SOIL_UNKNOWN;
            pending_count = 0;
        } else if (candidate == pending) {
            pending_count++;
        } else {
            pending = candidate;
            pending_count = 1;
        }
        ESP_LOGI(TAG, "soil %.0f %% (raw %d) candidate=%s confirmed=%s [%d/%d]",
                 pct, s.soil_raw, soil_state_str(candidate), soil_state_str(confirmed),
                 pending_count, CONFIRM_COUNT);

        /* A change is real only after CONFIRM_COUNT successive valid readings. */
        if (pending != SOIL_UNKNOWN && pending_count >= CONFIRM_COUNT) {
            soil_state_t previous = confirmed;
            confirmed = pending;
            pending = SOIL_UNKNOWN;
            pending_count = 0;
            int64_t now_ms = esp_timer_get_time() / 1000;

            if (previous == SOIL_UNKNOWN) {
                snprintf(reason, sizeof reason,
                         "Initial status report after startup (state confirmed by %d readings)", CONFIRM_COUNT);
                emit_event(EVT_INITIAL, confirmed, pct, &s, reason);
                alert_outstanding = (confirmed != SOIL_NORMAL);
            } else if (confirmed == SOIL_NORMAL) {
                if (alert_outstanding) {
                    snprintf(reason, sizeof reason,
                             "Recovery: soil moisture returned to the NORMAL range (%.0f %%)", pct);
                    emit_event(EVT_RECOVERY, confirmed, pct, &s, reason);
                    alert_outstanding = false;
                } else {
                    ESP_LOGI(TAG, "NORMAL again. No recovery message: the earlier alert was suppressed");
                }
            } else {   /* confirmed is DRY or WET */
                bool in_cooldown = last_alert_ms[confirmed] >= 0 &&
                                   (now_ms - last_alert_ms[confirmed]) < (int64_t)NOTIFY_COOLDOWN_S * 1000;
                if (in_cooldown) {
                    long long left = (long long)NOTIFY_COOLDOWN_S - (now_ms - last_alert_ms[confirmed]) / 1000;
                    ESP_LOGW(TAG, "%s alert SUPPRESSED by cool-down (%lld s left)",
                             soil_state_str(confirmed), left);
                } else {
                    if (confirmed == SOIL_DRY) {
                        snprintf(reason, sizeof reason,
                                 "Soil moisture %.0f %% fell below the DRY threshold (%d %%), confirmed by %d readings",
                                 pct, SOIL_DRY_ENTER_PCT, CONFIRM_COUNT);
                    } else {
                        snprintf(reason, sizeof reason,
                                 "Soil moisture %.0f %% rose above the WET threshold (%d %%), confirmed by %d readings",
                                 pct, SOIL_WET_ENTER_PCT, CONFIRM_COUNT);
                    }
                    emit_event(EVT_ALERT, confirmed, pct, &s, reason);
                    last_alert_ms[confirmed] = now_ms;
                    alert_outstanding = true;
                }
            }
        }

        /* Demonstration trigger: clearly labeled TEST, bypasses the cool-down. */
        if (test_requested) {
            snprintf(reason, sizeof reason, "Manual TEST trigger (cool-down bypassed, not a real alert)");
            emit_event(EVT_TEST, confirmed, pct, &s, reason);
        }
    }
}

void monitor_start(QueueHandle_t sample_q, QueueHandle_t event_q)
{
    s_sample_q = sample_q;
    s_event_q  = event_q;
    xTaskCreate(monitor_task, "monitor", MONITOR_TASK_STACK, NULL, MONITOR_TASK_PRIO, NULL);
}