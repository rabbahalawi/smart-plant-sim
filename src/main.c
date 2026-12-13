#include <stdlib.h>
#include <time.h>
#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "app_config.h"
#include "app_types.h"
#include "sim_sensors.h"
#include "monitor.h"
#include "notifier.h"
#include "wifi_manager.h"

static const char *TAG = "main";
EventGroupHandle_t g_app_events;

void app_main(void)
{
    ESP_LOGI(TAG, "Smart Plant Monitor (simulated sensors) starting");

    /* NVS (flash storage) is required by the Wi-Fi driver. */
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    setenv("TZ", TIMEZONE_POSIX, 1);   /* timestamps in local time */
    tzset();

    g_app_events = xEventGroupCreate();
    QueueHandle_t sample_q = xQueueCreate(SAMPLE_QUEUE_LEN, sizeof(sensor_sample_t));
    QueueHandle_t event_q  = xQueueCreate(EVENT_QUEUE_LEN, sizeof(notify_event_t));
    if (g_app_events == NULL || sample_q == NULL || event_q == NULL) {
        ESP_LOGE(TAG, "Not enough memory to create RTOS objects");
        return;
    }

    ESP_ERROR_CHECK(sim_sensors_init());
    notifier_start(event_q);
    monitor_start(sample_q, event_q);
    sim_sensors_start(sample_q);
    wifi_manager_start();              /* last: it sets event-group bits */
}