#include "notifier.h"
#include <stdbool.h>
#include <string.h>
#include "esp_log.h"
#include "app_config.h"
#include "app_types.h"
#include "channels.h"
#include "message_format.h"
#include "secrets.h"

static const char *TAG = "notifier";

enum { IDX_GMAIL = 0, IDX_WHATSAPP, IDX_TELEGRAM, IDX_X, IDX_DISCORD, CHANNEL_COUNT };
static const char *CHANNEL_NAME[CHANNEL_COUNT] = { "Gmail", "WhatsApp", "Telegram", "X", "Discord" };
static bool s_active[CHANNEL_COUNT];
static QueueHandle_t s_event_q;

static bool is_placeholder(const char *s)
{
    return s == NULL || s[0] == '\0' || strstr(s, "YOUR_") != NULL;
}

/* A channel is active only if it is enabled in app_config.h AND its credentials are filled in. */
static void decide_active_channels(void)
{
    s_active[IDX_GMAIL] = CHANNEL_GMAIL_ENABLED && !is_placeholder(SMTP_USER) &&
                          !is_placeholder(SMTP_APP_PASSWORD) && !is_placeholder(ALERT_EMAIL_TO);
    s_active[IDX_WHATSAPP] = CHANNEL_WHATSAPP_ENABLED && !is_placeholder(WHATSAPP_PHONE_NUMBER_ID) &&
                             !is_placeholder(WHATSAPP_ACCESS_TOKEN) && !is_placeholder(WHATSAPP_RECIPIENT);
    s_active[IDX_TELEGRAM] = CHANNEL_TELEGRAM_ENABLED && !is_placeholder(TELEGRAM_BOT_TOKEN) &&
                             !is_placeholder(TELEGRAM_CHAT_ID);
    s_active[IDX_X] = CHANNEL_X_ENABLED && !is_placeholder(X_API_KEY) && !is_placeholder(X_API_SECRET) &&
                      !is_placeholder(X_ACCESS_TOKEN) && !is_placeholder(X_ACCESS_TOKEN_SECRET);
    s_active[IDX_DISCORD] = CHANNEL_DISCORD_ENABLED && !is_placeholder(DISCORD_WEBHOOK_URL);                  

    for (int i = 0; i < CHANNEL_COUNT; i++) {
        ESP_LOGI(TAG, "%-8s : %s", CHANNEL_NAME[i],
                 s_active[i] ? "ACTIVE" : "DISABLED (switched off or credentials not filled in)");
    }
}

static ch_result_t send_on_channel(int idx, const char *subject, const char *full, const char *shortmsg)
{
    switch (idx) {
    case IDX_GMAIL:    return channel_smtp_send(subject, full);
    case IDX_WHATSAPP: return channel_whatsapp_send(full);
    case IDX_TELEGRAM: return channel_telegram_send(full);
    case IDX_DISCORD:  return channel_discord_send(full);
    default:           return channel_x_send(shortmsg);
    }
}

/* Slow network work lives here, so it can never delay sensing. */
static void notifier_task(void *arg)
{
    (void)arg;
    static char subject[96], full[512], shortmsg[320];   /* static: not on the task stack */
    notify_event_t ev;

    for (;;) {
        if (xQueueReceive(s_event_q, &ev, portMAX_DELAY) != pdTRUE) continue;

        msg_format_subject(&ev, subject, sizeof subject);
        msg_format_full(&ev, full, sizeof full);
        msg_format_short(&ev, shortmsg, sizeof shortmsg);
        ESP_LOGI(TAG, "Dispatching event: %s", subject);

        bool done[CHANNEL_COUNT];
        for (int i = 0; i < CHANNEL_COUNT; i++) done[i] = !s_active[i];

        for (int attempt = 1; attempt <= NOTIFY_MAX_ATTEMPTS; attempt++) {
            /* Wait for Wi-Fi AND a valid clock (TLS certificate checks and X signing need the time). */
            const EventBits_t need = APP_BIT_WIFI | APP_BIT_TIME;
            EventBits_t bits = xEventGroupWaitBits(g_app_events, need, pdFALSE, pdTRUE,
                                                   pdMS_TO_TICKS(NOTIFY_CONNECT_WAIT_MS));
            if ((bits & need) != need) {
                ESP_LOGE(TAG, "No network/clock for %d s - event dropped", NOTIFY_CONNECT_WAIT_MS / 1000);
                break;
            }

            bool all_done = true;
            for (int i = 0; i < CHANNEL_COUNT; i++) {
                if (done[i]) continue;
                ch_result_t r = send_on_channel(i, subject, full, shortmsg);
                if (r == CH_OK) {
                    done[i] = true;
                    ESP_LOGI(TAG, "%s: DELIVERED (attempt %d)", CHANNEL_NAME[i], attempt);
                } else if (r == CH_FATAL) {
                    done[i] = true;
                    ESP_LOGE(TAG, "%s: permanent failure, not retrying", CHANNEL_NAME[i]);
                } else {
                    all_done = false;
                    ESP_LOGW(TAG, "%s: temporary failure (attempt %d/%d)",
                             CHANNEL_NAME[i], attempt, NOTIFY_MAX_ATTEMPTS);
                }
            }
            if (all_done) break;
            if (attempt < NOTIFY_MAX_ATTEMPTS) {
                uint32_t wait_ms = (uint32_t)NOTIFY_BACKOFF_BASE_MS << (attempt - 1);
                ESP_LOGW(TAG, "Retrying in %u ms", (unsigned)wait_ms);
                vTaskDelay(pdMS_TO_TICKS(wait_ms));
            } else {
                for (int i = 0; i < CHANNEL_COUNT; i++) {
                    if (!done[i]) ESP_LOGE(TAG, "%s: GAVE UP after %d attempts", CHANNEL_NAME[i], attempt);
                }
            }
        }
    }
}

void notifier_start(QueueHandle_t event_q)
{
    s_event_q = event_q;
    decide_active_channels();
    xTaskCreate(notifier_task, "notifier", NOTIFIER_TASK_STACK, NULL, NOTIFIER_TASK_PRIO, NULL);
}