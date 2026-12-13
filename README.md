# Smart Plant Monitoring System (ESP32-S3, FreeRTOS, ESP-IDF)

**Mindanao State University – Iligan Institute of Technology**
College of Computer Studies · Department of Computer Applications
**BCA152 Microcontrollers** · Section: B186 · December 12, 2026
Instructor: Asst. Prof. Paul Rodolf P. Castor, M.Sc.

## Team

| Member | Role | Main responsibilities |
|---|---|---|
| **Rabbah Alawi** | Project Lead / Firmware Developer | ESP-IDF project setup, FreeRTOS task design, sensor and notification code, GitHub repository |
| **Gazawe Casim** | Hardware and Testing Engineer | Wiring, potentiometer calibration, DHT11 checks, test execution and logs |
| **Abdul Haq Suba** | API Integration and Documentation | Gmail/Telegram/Discord setup, evidence screenshots, technical report |

---

## Abstract

This project is an IoT plant monitor built on an **ESP32-S3** using **ESP-IDF** and its built-in **FreeRTOS**. It reads soil moisture, air temperature, and relative humidity, classifies the plant as **DRY, NORMAL, or WET**, and sends alerts to the owner over **Gmail (SMTP), Telegram, and Discord**. Soil moisture is **simulated with a potentiometer**. Temperature and humidity come from a **real DHT11 sensor**. The firmware uses periodic sampling, queues, an event group, hysteresis, three-reading confirmation, a notification cool-down, Wi-Fi reconnection with backoff, TLS certificate verification, and bounded retries.

---

## 1. Problem and Objectives

A plant owner cannot watch a plant all day. The device should sense the plant's condition and report meaningful changes without constant messages.

**Objectives**
1. Interface a soil-moisture signal and a DHT11 with the ESP32-S3 and convert raw readings into physical or interpreted values.
2. Design concurrent firmware with FreeRTOS tasks, queues, and event-group signaling.
3. Classify soil state with hysteresis and confirm changes before notifying.
4. Deliver notifications through three Internet services with secure transport.
5. Handle faults: invalid readings, Wi-Fi loss, and service errors.
6. Document, test, and publish the project in a reproducible GitHub repository.

---

## 2. Scope and Differences from the Original Brief

| Item | Original brief | This project | Reason |
|---|---|---|---|
| Soil sensor | Capacitive soil moisture sensor | **Potentiometer (simulated)** | Instructor allowed soil moisture to be simulated |
| Temperature / humidity | DHT22 | **DHT11 (real)** | Instructor specified DHT11 |
| Communication services | Gmail, WhatsApp, Telegram, X | **Gmail, Telegram, Discord** | Instructor set the minimum at three APIs December 13, 2026 |
| WhatsApp, X | Required | Implemented in code, **disabled** by configuration switch | Meta setup is heavy, the free third-party route was full, and X apps created after Dec 1, 2026 use OAuth 2.0 with paid credits |
| Board | Classic ESP32 | ESP32-S3-N16R8 | Available hardware |

Automatic irrigation, a mobile app, a cloud database, and machine learning are outside the scope, as stated in the brief.

**Framework compliance:** the project uses PlatformIO with `framework = espidf`. No Arduino framework, Arduino libraries, or `setup()`/`loop()` structure are used. The entry point is `app_main()`.

---

## 3. System Overview

```
 Potentiometer ──► ADC1 (GPIO1) ─┐
 (simulated soil)                ├──► sensor_task ──► sample queue ──► monitor_task ──► event queue ──► notifier_task
 DHT11 ──► GPIO4 ────────────────┘    (every 5 s)                     (state, hysteresis,               (Wi-Fi + TLS)
                                                                        3-reading confirm,                  │
 BOOT button (GPIO0) ──► button_task ──► event group (TEST bit) ──►     cool-down)                          ▼
                                                                                              Gmail · Telegram · Discord
 Wi-Fi events ──► event group (WIFI bit, TIME bit)
```

**Data flow:** raw readings → validated values → calibrated soil % → state (DRY/NORMAL/WET) → confirmed event (initial report, alert, recovery, or test) → formatted message → delivery with retries.

---

## 4. Hardware Design

### 4.1 Components

| Component | Purpose |
|---|---|
| ESP32-S3-N16R8 (DevKitC-1 compatible), 16 MB flash, 8 MB PSRAM | Microcontroller with Wi-Fi |
| Potentiometer (3-leg) | Simulated soil-moisture sensor (analog voltage) |
| DHT11 module | Real temperature and humidity (single-wire digital) |
| Breadboard, jumper wires, USB-C data cable | Connections, power, programming, logs |

### 4.2 Pin assignment

| Component | Component pin | ESP32-S3 pin | Type |
|---|---|---|---|
| Potentiometer | Outer leg 1 | 3V3 | Power |
| Potentiometer | **Middle leg (wiper)** | **GPIO1** (ADC1_CH0) | Analog signal |
| Potentiometer | Outer leg 2 | GND | Ground |
| DHT11 | VCC | 3V3 | Power |
| DHT11 | DATA | **GPIO4** | Digital data |
| DHT11 | GND | GND | Ground |
| Onboard BOOT button | (built in) | GPIO0 | Digital input (test trigger) |

### 4.3 Pin selection and electrical notes
- **GPIO1 (ADC1)** is used because ADC2 can conflict with Wi-Fi on the ESP32-S3.
- **GPIO35, 36, 37** are used by the octal PSRAM on N16R8 modules. **GPIO26–32** are used by flash/PSRAM. **GPIO0, 3, 45, 46** are strapping pins. None are used, apart from GPIO0 as a button input after boot.
- All devices run from **3.3 V**, because the ESP32-S3 GPIOs are not 5 V tolerant.
- A DHT11 **module** normally includes a pull-up resistor. A bare sensor needs a 4.7–10 kΩ resistor from DATA to VCC.
- The potentiometer divider draws a very small current and needs no supporting parts. The firmware averages 16 ADC samples to reduce noise.

---

## 5. Firmware Architecture

**Environment:** PlatformIO platform `espressif32 @ 6.10.0`, ESP-IDF **5.4.0**, board `esp32-s3-devkitc-1` (flash size overridden to 16 MB), custom partition table with a 3 MB application slot.

### 5.1 Tasks

| Task | Priority | Stack (bytes) | Responsibility |
|---|---|---|---|
| `sensor_task` | 6 (highest) | 4096 | Reads the potentiometer and DHT11 every 5 s using `vTaskDelayUntil()` |
| `button_task` | 5 | 2560 | Polls the BOOT button every 20 ms and requests a test message |
| `monitor_task` | 5 | 5120 | Converts soil value to %, applies hysteresis, confirms state, applies the cool-down, creates events |
| `notifier_task` | 3 (lowest) | 12288 | Waits for Wi-Fi and clock, sends to each channel, retries with backoff |

Sensing has the highest priority, and slow network work has the lowest, so a stuck network request cannot delay sampling.

### 5.2 Inter-task communication and synchronization

| Mechanism | Used for |
|---|---|
| **Queue** `sample_queue` (length 4) | `sensor_task` → `monitor_task`, one `sensor_sample_t` per item |
| **Queue** `event_queue` (length 8) | `monitor_task` → `notifier_task`, one `notify_event_t` per item |
| **Event group** | `WIFI` bit (connected), `TIME` bit (SNTP synced), `TEST` bit (button pressed) |

**Data ownership:** queue items are copied **by value**, so tasks never share pointers to each other's data.

### 5.3 Modules

| File | Purpose |
|---|---|
| `main.c` | `app_main()`: NVS, timezone, queues, event group, task creation |
| `sim_sensors.c` | ADC (potentiometer) and DHT11 acquisition, validation, button task |
| `dht11.c` | DHT11 single-wire driver with checksum and range checks |
| `monitor.c` | Calibration, classification, confirmation, cool-down |
| `message_format.c` | Subject and body formatting |
| `wifi_manager.c` | Wi-Fi events, exponential-backoff reconnect, SNTP |
| `notifier.c` | Event dispatcher with retries |
| `channels_http.c`, `channel_smtp.c`, `channel_x.c` | Telegram, Discord, WhatsApp, Gmail (SMTP over TLS), and X clients |
| `app_config.h` | All tunable settings |
| `secrets.h` (ignored by Git) | Credentials. `config.example` has placeholders only. |

### 5.4 Notification policy

| Event | When it is sent |
|---|---|
| **Initial status** | Once after startup, when the first state has been confirmed by 3 valid readings |
| **Alert** | A confirmed change to DRY or WET, unless suppressed by the cool-down |
| **Recovery** | A confirmed return to NORMAL, only if the earlier alert was actually sent |
| **Test** | When BOOT is pressed. It is labeled TEST and bypasses the cool-down. |

- **Sampling:** every 5 s (the DHT11 limit is about 1 read per second).
- **Confirmation:** a new state needs **3 successive valid readings** (about 15 s).
- **Cool-down:** an identical alert is not repeated for **15 minutes** (900 s). It was shortened to 60 s for demonstration.

---

## 6. Sensor Calibration and Validation

### 6.1 Soil (potentiometer, simulated)
The potentiometer behaves like a capacitive sensor, where a **higher raw value means drier soil**.

```
moisture % = (SOIL_RAW_DRY − raw) × 100 ÷ (SOIL_RAW_DRY − SOIL_RAW_WET)     clamped to 0..100
```

| Parameter | Value | Meaning |
|---|---|---|
| `SOIL_RAW_DRY` | 3600 | Raw value = 0 % (dry reference) |
| `SOIL_RAW_WET` | 600 | Raw value = 100 % (wet reference) |
| Valid raw range | 100 – 3900 | Outside = invalid (simulated sensor fault) |
| ADC | 12-bit, 12 dB attenuation, 16-sample average | Reads about 0 to 3.1 V |

### 6.2 Thresholds with hysteresis

| State | Enter | Leave |
|---|---|---|
| DRY | below 30 % | at or above 35 % |
| WET | above 70 % | at or below 65 % |
| NORMAL | between the above | – |

Hysteresis prevents repeated state flipping when the value hovers near a threshold. The thresholds are for demonstration and need adjusting for a specific plant and soil.

### 6.3 DHT11 (real)
- Range 0–50 °C and 20–90 % RH, in whole numbers (about ±2 °C and ±5 % RH).
- A reading is rejected on timeout, checksum error, or an implausible value. Up to 3 attempts are made per cycle.
- A failed reading is flagged `INVALID` and appears as `N/A (sensor error)` in messages. A failed sensor is **never** reported as a normal reading.

---

## 7. Communication and Security Design

| Channel | Method | Authentication | Success indicator |
|---|---|---|---|
| **Gmail** | SMTP over implicit TLS (`smtp.gmail.com:465`) written with `esp-tls` | Google **App Password** | Reply `235`, then `250` after `DATA`. Email visible in the inbox |
| **Telegram** | HTTPS POST to the Bot API `sendMessage` | Bot token and chat ID | HTTP 200, message visible in the chat |
| **Discord** | HTTPS POST to a channel webhook | Webhook URL | HTTP 204, message visible in the channel |
| WhatsApp, X | Implemented, **disabled** | – | – |

**Security and reliability measures**
- **TLS certificate verification is enabled** using the ESP-IDF certificate bundle. It is never disabled.
- The notifier waits for the **SNTP clock** before sending, since certificate checks need correct time.
- **Secrets** are kept in `src/secrets.h`, which is excluded by `.gitignore`. Only `config.example` (placeholders) is committed. Tokens and passwords are never logged.
- **Retries are bounded:** up to 3 attempts with backoff (3 s, then 6 s). HTTP 429 and 5xx are retried. Other 4xx errors (such as an invalid token) are treated as permanent failures.
- Discord messages disable mentions, so they cannot ping users.
- **Wi-Fi recovery:** on disconnect, the manager retries with exponential backoff (1 s up to 30 s) while sensing continues. Queued events are delivered after reconnection.

**Sample message**
```
[Plant-01] ALERT - soil DRY
Reason: Soil moisture 22 % fell below the DRY threshold (30 %), confirmed by 3 readings
Soil moisture: 22 % (raw ADC 2940)
Temperature: 29 C
Relative humidity: 67 %
Time: 2026-12-08 21:58:24 PHT
Note: soil moisture is simulated with a potentiometer; temperature and humidity are from a DHT11.
```

---

## 8. Build and Reproduce

**Requirements:** Visual Studio Code with the PlatformIO extension, Git, an ESP32-S3-N16R8 board, and a 2.4 GHz Wi-Fi network.

```ini
; platformio.ini
[env:esp32s3_n16r8]
platform = espressif32 @ 6.10.0
board = esp32-s3-devkitc-1
framework = espidf
board_upload.flash_size = 16MB
board_upload.maximum_size = 16777216
board_build.partitions = partitions.csv
upload_speed = 460800
monitor_speed = 115200
monitor_filters = esp32_exception_decoder
```

**Steps**
1. Clone the repository and open the folder in VS Code.
2. Copy `config.example` to `src/secrets.h` and fill in your own values (Wi-Fi, Gmail App Password, Telegram token and chat ID, Discord webhook URL). **Never commit `secrets.h`.**
3. Wire the circuit as in section 4.2.
4. Build: `pio run`
5. Plug the board into the **UART** USB-C port and upload: `pio run -t upload` (if it fails to connect, hold BOOT, tap RESET, release BOOT).
6. Open the serial monitor: `pio device monitor`
7. Demonstration: leave the knob in the middle for the initial status. Turn it toward DRY for about 15 s for an alert. Return it for a recovery. Press BOOT for a test message.

**Channel switches** (`src/app_config.h`)
```c
#define CHANNEL_GMAIL_ENABLED     1
#define CHANNEL_WHATSAPP_ENABLED  0
#define CHANNEL_TELEGRAM_ENABLED  1
#define CHANNEL_X_ENABLED         0
#define CHANNEL_DISCORD_ENABLED   1
```

---

## 9. Test Methodology and Results

Tests use the real DHT11 and ADC input and real service responses. Fill in each result after running it.

| ID | Test | Method | Expected | Result | Evidence |
|---|---|---|---|---|---|
| T1 | Startup and sensing | Reset, watch the log | Clean boot, `SAMPLE` every 5 s with units, SNTP sync | [Pass] |
| T2 | Calibration and states | Turn the knob toward DRY, then back | Confirmation 1/3 to 3/3, DRY alert, then recovery | [Pass] |
| T3a | Invalid soil reading | Turn the knob to an end stop | `INVALID`, no normal report | [Pass] |
| T3b | Invalid DHT11 reading | Unplug the DHT11 DATA wire | Read fails 3 times, `N/A (sensor error)` | [Pass]
| T4 | Notification policy | Trigger DRY twice within the cool-down | Second alert logged as `SUPPRESSED` | [Pass]
| T5 | Wi-Fi loss | Turn off the hotspot, then restore it | Sensing continues, reconnect, queued event delivered | [Pass]
| T6 | Service error | Use a wrong Telegram token | `HTTP 4xx`, permanent failure, no endless loop | [Pass]
| T7 | Three-channel delivery | Press BOOT | One message each in Gmail, Telegram, Discord with matching readings | [Pass]
| T8 | Restart and recovery | Reset several times | No crash or hang, no credentials in logs | [Pass]

**Delivery evidence already recorded:** Gmail delivered a RECOVERY notification (`[Plant-01] RECOVERY: soil NORMAL`) on 2026-12-08 at 21:58:24 PHT, with a matching serial log. [Add the Telegram and Discord evidence.]

---

## 10. Limitations

- Soil moisture is **simulated**, so real soil response, drift, and sensor noise are not exercised.
- The DHT11 has coarse resolution (whole numbers) and limited accuracy (about ±2 °C, ±5 % RH).
- Only **three** channels are active. WhatsApp and X are implemented but disabled.
- Discord and Gmail credentials are secrets, and Gmail requires an App Password that must be revoked after use.
- Thresholds and the cool-down are generic and are not tuned for a specific plant.
- The firmware has had limited long-duration testing. 

---

## 11. Conclusion

The project shows a complete embedded IoT pipeline (sense, process, communicate) on an ESP32-S3 using ESP-IDF and FreeRTOS. It combines a simulated soil sensor with a real DHT11, validates readings, confirms state changes with hysteresis, and sends alerts over three Internet services without flooding the recipient.

---

## 12. Repository Structure

```
smart-plant-sim/
├── platformio.ini
├── CMakeLists.txt
├── partitions.csv
├── sdkconfig.defaults
├── config.example           # placeholders only, no secrets
├── .gitignore
├── README.md
├── src/
│   ├── CMakeLists.txt
│   ├── main.c  sim_sensors.c/.h  dht11.c/.h  monitor.c/.h
│   ├── message_format.c/.h  wifi_manager.c/.h  notifier.c/.h
│   ├── channels.h  channels_http.c  channel_smtp.c  channel_x.c
│   └── app_config.h  app_types.h  secrets.h   # secrets.h is NOT committed
└── docs/
    ├── architecture/        # wiring, block, task and data-flow diagrams
    └── results/             # redacted logs and screenshots
```

---

## 13. References

- Espressif, *ESP-IDF Programming Guide*, https://docs.espressif.com/projects/esp-idf/
- PlatformIO, *Espressif ESP-IDF framework*, https://docs.platformio.org/en/latest/frameworks/espidf.html
- Telegram, *Bot API*, https://core.telegram.org/bots/api
- Discord, *Webhooks documentation*, https://discord.com/developers/docs
- Google, *Sign in with App Passwords*, https://support.google.com/accounts/answer/185833
- DHT11 datasheet
- BCA152 Project No. 1 specification, Asst. Prof. Paul Rodolf P. Castor, M.Sc.

*Academic integrity note:* "AI tools were used for guidance and code drafting, and all code was reviewed, tested, and understood by the team."
