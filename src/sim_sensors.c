#include "sim_sensors.h"
#include <string.h>
#include <time.h>
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "app_config.h"
#include "dht11.h"

static const char *TAG = "sensors";
static adc_oneshot_unit_handle_t s_adc;

esp_err_t sim_sensors_init(void)
{
    /* Potentiometer = simulated soil sensor. ADC1, one-shot mode. */
    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id  = POT_ADC_UNIT,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    esp_err_t err = adc_oneshot_new_unit(&unit_cfg, &s_adc);
    if (err != ESP_OK) return err;

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten    = ADC_ATTEN_DB_12,        /* measures about 0 to 3.1 V */
        .bitwidth = ADC_BITWIDTH_DEFAULT,   /* 12 bit: 0..4095 */
    };
    err = adc_oneshot_config_channel(s_adc, POT_ADC_CHANNEL, &chan_cfg);
    if (err != ESP_OK) return err;

    /* BOOT button: input with pull-up (pressed = 0) */
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << BUTTON_GPIO,
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&io);
    if (err != ESP_OK) return err;

    err = dht11_init();
    if (err != ESP_OK) return err;

    ESP_LOGI(TAG, "Soil (simulated): pot on GPIO%d | Temp/Humidity: DHT11 on GPIO%d | BOOT button = test message",
             POT_GPIO, DHT11_GPIO);
    return ESP_OK;
}

static esp_err_t read_pot_raw(int *raw_out)
{
    int sum = 0;
    for (int i = 0; i < ADC_OVERSAMPLES; i++) {
        int v = 0;
        esp_err_t err = adc_oneshot_read(s_adc, POT_ADC_CHANNEL, &v);
        if (err != ESP_OK) return err;
        sum += v;
    }
    *raw_out = sum / ADC_OVERSAMPLES;
    return ESP_OK;
}

esp_err_t sim_sensors_read(sensor_sample_t *out)
{
    int raw = 0;
    esp_err_t err = read_pot_raw(&raw);
    if (err != ESP_OK) return err;

    memset(out, 0, sizeof *out);
    out->soil_raw   = raw;
    /* Out-of-range raw value = pretend the soil sensor is broken/disconnected. */
    out->soil_valid = (raw >= SIM_RAW_MIN_VALID && raw <= SIM_RAW_MAX_VALID);

    /* DHT11 is a real sensor and sometimes fails a single read, so try up to 3 times. */
    float t = 0.0f, h = 0.0f;
    esp_err_t dht_err = ESP_FAIL;
    for (int attempt = 1; attempt <= DHT11_MAX_ATTEMPTS; attempt++) {
        dht_err = dht11_read(&t, &h);
        if (dht_err == ESP_OK) break;
        ESP_LOGW(TAG, "DHT11 read failed (%s), attempt %d/%d",
                 esp_err_to_name(dht_err), attempt, DHT11_MAX_ATTEMPTS);
        if (attempt < DHT11_MAX_ATTEMPTS) vTaskDelay(pdMS_TO_TICKS(DHT11_RETRY_DELAY_MS));
    }
    out->dht_valid = (dht_err == ESP_OK);     /* never pretend a failed read succeeded */
    if (out->dht_valid) {
        out->temp_c  = t;
        out->hum_pct = h;
    }

    out->timestamp = time(NULL);
    out->uptime_s  = (uint32_t)(esp_timer_get_time() / 1000000);
    return ESP_OK;
}

/* Periodic acquisition. vTaskDelayUntil keeps an exact 5 s period (no drift). */
static void sensor_task(void *arg)
{
    QueueHandle_t sample_q = (QueueHandle_t)arg;
    TickType_t last_wake = xTaskGetTickCount();

    for (;;) {
        sensor_sample_t s;
        esp_err_t err = sim_sensors_read(&s);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "SAMPLE soil_raw=%d (%s) | DHT11 temp=%.0f C hum=%.0f %% (%s)",
                     s.soil_raw, s.soil_valid ? "valid" : "INVALID",
                     s.temp_c, s.hum_pct, s.dht_valid ? "valid" : "INVALID");
            if (xQueueSend(sample_q, &s, 0) != pdTRUE) {
                ESP_LOGW(TAG, "Sample queue full - sample dropped");
            }
        } else {
            ESP_LOGE(TAG, "ADC read failed: %s", esp_err_to_name(err));
        }
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(SENSOR_PERIOD_MS));
    }
}

/* BOOT button: press and release = request a test message. */
static void button_task(void *arg)
{
    (void)arg;
    bool was_pressed = false;
    int held_ms = 0;

    for (;;) {
        bool pressed = (gpio_get_level(BUTTON_GPIO) == 0);
        if (pressed) {
            held_ms += BUTTON_POLL_MS;
        } else if (was_pressed) {                       /* just released */
            if (held_ms >= BUTTON_DEBOUNCE_MS) {        /* ignore contact bounce */
                xEventGroupSetBits(g_app_events, APP_BIT_TEST);
                ESP_LOGI(TAG, ">>> TEST message requested (sent with the next sample)");
            }
            held_ms = 0;
        }
        was_pressed = pressed;
        vTaskDelay(pdMS_TO_TICKS(BUTTON_POLL_MS));
    }
}

void sim_sensors_start(QueueHandle_t sample_q)
{
    xTaskCreate(sensor_task, "sensor", SENSOR_TASK_STACK, (void *)sample_q, SENSOR_TASK_PRIO, NULL);
    xTaskCreate(button_task, "button", BUTTON_TASK_STACK, NULL, BUTTON_TASK_PRIO, NULL);
}