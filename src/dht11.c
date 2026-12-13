#include "dht11.h"
#include <string.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "app_config.h"

static const char *TAG = "dht11";
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

/* Waits while the pin is at `level`. Returns the microseconds it stayed there, or -1 on timeout. */
static int wait_while_level(int level, int timeout_us)
{
    int64_t start = esp_timer_get_time();
    while (gpio_get_level(DHT11_GPIO) == level) {
        if (esp_timer_get_time() - start > timeout_us) return -1;
    }
    return (int)(esp_timer_get_time() - start);
}

/* Reads the 40-bit frame: humidity(2 bytes), temperature(2 bytes), checksum. */
static esp_err_t read_frame(uint8_t data[5])
{
    esp_err_t err = ESP_OK;
    memset(data, 0, 5);

    /* Start signal: the ESP32 pulls the line low for 20 ms (datasheet minimum 18 ms). */
    gpio_set_level(DHT11_GPIO, 0);
    esp_rom_delay_us(20000);

    /* The bit timing is in microseconds, so keep interrupts out for these ~4 ms. */
    portENTER_CRITICAL(&s_mux);
    gpio_set_level(DHT11_GPIO, 1);              /* release the line: the pull-up makes it high */
    esp_rom_delay_us(30);

    /* The sensor answers with ~80 us low, then ~80 us high. */
    if (wait_while_level(1, 100) < 0 || wait_while_level(0, 100) < 0 || wait_while_level(1, 100) < 0) {
        err = ESP_ERR_TIMEOUT;
    } else {
        for (int i = 0; i < 40; i++) {
            if (wait_while_level(0, 100) < 0) { err = ESP_ERR_TIMEOUT; break; }   /* ~50 us low */
            int high_us = wait_while_level(1, 120);                              /* 26-28 us = 0, ~70 us = 1 */
            if (high_us < 0) { err = ESP_ERR_TIMEOUT; break; }
            data[i / 8] <<= 1;
            if (high_us > 40) data[i / 8] |= 1;
        }
    }
    portEXIT_CRITICAL(&s_mux);
    return err;
}

esp_err_t dht11_init(void)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << DHT11_GPIO,
        .mode         = GPIO_MODE_INPUT_OUTPUT_OD,   /* open-drain: pulls low, never drives high */
        .pull_up_en   = GPIO_PULLUP_ENABLE,          /* extra help only. A bare sensor needs a 4.7-10k resistor. */
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&io);
    if (err != ESP_OK) return err;
    gpio_set_level(DHT11_GPIO, 1);
    ESP_LOGI(TAG, "DHT11 DATA on GPIO%d", DHT11_GPIO);
    vTaskDelay(pdMS_TO_TICKS(1000));                 /* the sensor needs ~1 s after power-up */
    return ESP_OK;
}

esp_err_t dht11_read(float *temp_c, float *hum_pct)
{
    uint8_t d[5];
    esp_err_t err = read_frame(d);
    if (err != ESP_OK) return err;

    uint8_t sum = (uint8_t)(d[0] + d[1] + d[2] + d[3]);
    if (sum != d[4]) return ESP_ERR_INVALID_CRC;

    float hum  = (float)d[0];     /* DHT11 resolution is whole numbers: decimal bytes are ignored */
    float temp = (float)d[2];
    if (temp < DHT11_TEMP_MIN_C || temp > DHT11_TEMP_MAX_C ||
        hum < DHT11_HUM_MIN_PCT || hum > DHT11_HUM_MAX_PCT) {
        ESP_LOGW(TAG, "Implausible values: %.0f C, %.0f %%", temp, hum);
        return ESP_ERR_INVALID_RESPONSE;
    }
    *temp_c = temp;
    *hum_pct = hum;
    return ESP_OK;
}