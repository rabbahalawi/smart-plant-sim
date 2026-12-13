#pragma once
/* All tunable settings in one place. Change values here, not inside the logic. */

/* ---- Identity and time ---- */
#define PLANT_ID                "Plant-01"
#define TIMEZONE_POSIX          "PHT-8"            /* Philippines = UTC+8 */
#define NTP_SERVER              "pool.ntp.org"

/* ---- Pins (ESP32-S3) ---- */
#define POT_GPIO                1                  /* informational: GPIO1 = ADC1 channel 0 */
#define POT_ADC_UNIT            ADC_UNIT_1
#define POT_ADC_CHANNEL         ADC_CHANNEL_0      /* ESP32-S3: GPIO1 = ADC1_CH0 */
#define BUTTON_GPIO             0                  /* onboard BOOT button. Use 4 + jumper if none. */

/* ---- Sampling ---- */
#define SENSOR_PERIOD_MS        5000               /* DHT11 must not be read faster than ~1 s */
#define ADC_OVERSAMPLES         16                 /* averaging reduces ADC noise */
#define SIM_RAW_MIN_VALID       100                /* below this = "soil sensor fault" (pot at end-stop) */
#define SIM_RAW_MAX_VALID       3900               /* above this = "soil sensor fault" */

/* ---- DHT11 (real temperature/humidity sensor) ---- */
#define DHT11_GPIO              4                  /* DHT11 DATA pin -> GPIO4 */
#define DHT11_MAX_ATTEMPTS      3                  /* single reads sometimes fail: try up to 3 times */
#define DHT11_RETRY_DELAY_MS    1100               /* DHT11 needs >= 1 s between reads */
#define DHT11_TEMP_MIN_C        0                  /* DHT11 datasheet range: 0..50 C */
#define DHT11_TEMP_MAX_C        50
#define DHT11_HUM_MIN_PCT       0                  /* accuracy is best at 20..90 % RH */
#define DHT11_HUM_MAX_PCT       100

/* ---- Soil calibration (YOU should re-measure these. See Section 9) ----
 * Like many capacitive sensors: HIGHER raw value = DRIER soil.             */
#define SOIL_RAW_DRY            3600               /* raw value that means 0 % moisture   */
#define SOIL_RAW_WET            600                /* raw value that means 100 % moisture */

/* ---- State thresholds with hysteresis (percent) ---- */
#define SOIL_DRY_ENTER_PCT      30                 /* become DRY  below 30 % */
#define SOIL_DRY_EXIT_PCT       35                 /* leave  DRY  at/above 35 % */
#define SOIL_WET_ENTER_PCT      70                 /* become WET  above 70 % */
#define SOIL_WET_EXIT_PCT       65                 /* leave  WET  at/below 65 % */

/* ---- Notification policy ---- */
#define CONFIRM_COUNT           3                  /* successive valid readings to confirm a change */
#define NOTIFY_COOLDOWN_S       60                /* 15 min between identical alerts. Use 60 to demo. */
#define NOTIFY_MAX_ATTEMPTS     3
#define NOTIFY_BACKOFF_BASE_MS  3000               /* waits 3 s, then 6 s between retries */
#define NOTIFY_CONNECT_WAIT_MS  300000             /* wait up to 5 min for Wi-Fi/time, then drop event */

/* ---- Button ---- */
#define BUTTON_POLL_MS          20
#define BUTTON_DEBOUNCE_MS      40
#define BUTTON_LONG_PRESS_MS    1500

/* ---- Network ---- */
#define WIFI_RECONNECT_MIN_MS   1000
#define WIFI_RECONNECT_MAX_MS   30000
#define HTTP_TIMEOUT_MS         10000
#define SMTP_TIMEOUT_MS         15000
#define SMTP_HOST               "smtp.gmail.com"
#define SMTP_PORT               465                /* implicit TLS */

/* ---- Turn channels on/off while testing one at a time ---- */
#define CHANNEL_GMAIL_ENABLED     1
#define CHANNEL_WHATSAPP_ENABLED  0
#define CHANNEL_TELEGRAM_ENABLED  1
#define CHANNEL_X_ENABLED         0
#define CHANNEL_DISCORD_ENABLED   1

/* ---- RTOS sizing (stack sizes are in BYTES on ESP-IDF) ---- */
#define SAMPLE_QUEUE_LEN        4
#define EVENT_QUEUE_LEN         8
#define SENSOR_TASK_STACK       4096
#define SENSOR_TASK_PRIO        6                  /* highest: sensing is time-critical */
#define BUTTON_TASK_STACK       2560
#define BUTTON_TASK_PRIO        5
#define MONITOR_TASK_STACK      5120
#define MONITOR_TASK_PRIO       5
#define NOTIFIER_TASK_STACK     12288              /* TLS needs a big stack */
#define NOTIFIER_TASK_PRIO      3                  /* lowest: slow network work */