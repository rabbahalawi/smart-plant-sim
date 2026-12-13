#include "wifi_manager.h"
#include <string.h>
#include <sys/time.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "app_config.h"
#include "app_types.h"
#include "secrets.h"

static const char *TAG = "wifi_mgr";

static esp_timer_handle_t s_reconnect_timer;
static uint32_t s_backoff_ms = WIFI_RECONNECT_MIN_MS;
static bool     s_sntp_started = false;
static int64_t  s_lost_at_us = 0;

static void reconnect_cb(void *arg)
{
    (void)arg;
    esp_wifi_connect();
}

static void time_sync_cb(struct timeval *tv)
{
    (void)tv;
    xEventGroupSetBits(g_app_events, APP_BIT_TIME);
    ESP_LOGI(TAG, "Clock synchronized with SNTP");
}

/* Runs in the ESP-IDF event task. Never block here, so reconnects use a timer. */
static void event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *d = (wifi_event_sta_disconnected_t *)data;
        xEventGroupClearBits(g_app_events, APP_BIT_WIFI);
        if (s_lost_at_us == 0) s_lost_at_us = esp_timer_get_time();
        ESP_LOGW(TAG, "Wi-Fi not connected (reason %d). Retrying in %u ms. Sensing continues locally.",
                 (int)d->reason, (unsigned)s_backoff_ms);
        esp_timer_start_once(s_reconnect_timer, (uint64_t)s_backoff_ms * 1000ULL);
        s_backoff_ms *= 2;                                  /* exponential backoff */
        if (s_backoff_ms > WIFI_RECONNECT_MAX_MS) s_backoff_ms = WIFI_RECONNECT_MAX_MS;
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "Connected. IP address: " IPSTR, IP2STR(&e->ip_info.ip));
        s_backoff_ms = WIFI_RECONNECT_MIN_MS;
        if (s_lost_at_us != 0) {
            ESP_LOGI(TAG, "Wi-Fi RESTORED after %lld s",
                     (long long)((esp_timer_get_time() - s_lost_at_us) / 1000000));
            s_lost_at_us = 0;
        }
        xEventGroupSetBits(g_app_events, APP_BIT_WIFI);
        if (!s_sntp_started) {
            esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
            esp_sntp_setservername(0, NTP_SERVER);
            sntp_set_time_sync_notification_cb(time_sync_cb);
            esp_sntp_init();
            s_sntp_started = true;
        }
    }
}

void wifi_manager_start(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));

    const esp_timer_create_args_t targs = { .callback = reconnect_cb, .name = "wifi_reconnect" };
    ESP_ERROR_CHECK(esp_timer_create(&targs, &s_reconnect_timer));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, NULL, NULL));

    wifi_config_t wc;
    memset(&wc, 0, sizeof wc);
    strlcpy((char *)wc.sta.ssid, WIFI_SSID, sizeof wc.sta.ssid);
    strlcpy((char *)wc.sta.password, WIFI_PASSWORD, sizeof wc.sta.password);
    wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    wc.sta.pmf_cfg.capable = true;
    wc.sta.pmf_cfg.required = false;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(TAG, "Wi-Fi started, connecting to \"%s\" (2.4 GHz only)", WIFI_SSID);
}