# Arduino IDE Setup Guide

This guide covers building and flashing the **Stream Deck Pro WiFi** firmware using **Arduino IDE 2.x** instead of PlatformIO.

## 1. Sketch Location

Open the Arduino IDE sketch folder in this repository:

```
stream_deck_pro_wifi/stream_deck_pro_wifi.ino
```

All required headers and `.cpp` implementation files (`pins.h`, `protocol.h`, `icons.h`, `inputs.h`, `inputs.cpp`, `ui_lvgl.h`, `ui_lvgl.cpp`, `ble_transport.h`, `ble_transport.cpp`, `wifi_portal.h`, `wifi_portal.cpp`, `lv_conf.h`) are placed directly alongside `stream_deck_pro_wifi.ino` so Arduino IDE compiles them automatically.

## 2. Board Manager & Settings

1. In Arduino IDE, open **Settings / Preferences** and add the Espressif ESP32 Board Manager URL if not already present:
   ```
   https://espressif.github.io/arduino-esp32/package_esp32_index.json
   ```
2. Open **Tools > Board > Boards Manager...**, search for **`esp32`** by **Espressif Systems**, and install it.
3. Select **Tools > Board > esp32 > ESP32S3 Dev Module**.
4. Configure the **Tools** menu:
   - **USB CDC On Boot**: `Enabled`
   - **Flash Size**: `8MB (64Mb)` (or match your specific ESP32-S3-DevKitC-1 variant)
   - **PSRAM**: `OPI PSRAM` (for R8 variants, or `Disabled` if your board has no PSRAM)
   - **Upload Speed**: `921600`

## 3. Install Required Libraries

Open **Tools > Manage Libraries...** and install the following libraries:

| Library | Version | Author / Notes |
|---|---|---|
| `lvgl` | `8.3.11` | kisvegabor (pin to 8.3.x, **not** 9.x) |
| `NimBLE-Arduino` | `2.x` | h2zero (BLE GATT NUS + HID Consumer Control) |
| `ArduinoJson` | `7.x` (e.g. `7.0.4`+) | Benoit Blanchon |
| `ESP32Encoder` | `0.11.6`+ | Kevin Harrington (`madhephaestus`, fallback when IDF5 PCNT is unavailable) |
| `Adafruit SSD1306` | `2.5.10`+ | Adafruit |
| `Adafruit GFX Library` | `1.11.9`+ | Adafruit |

## 4. Configure `lv_conf.h` for LVGL

Arduino IDE compiles libraries in `~/Documents/Arduino/libraries/` separately from the sketch directory, so `lvgl` looks for `lv_conf.h` in the `libraries/` root.

Copy `lv_conf.h` from the sketch folder to your Arduino `libraries/` folder:

```bash
cp stream_deck_pro_wifi/lv_conf.h ~/Documents/Arduino/libraries/lv_conf.h
```

## 5. Build & Upload

1. Connect the ESP32-S3-DevKitC-1 via USB and select its port under **Tools > Port**.
2. Click **Verify** (checkmark) to compile, then **Upload** (arrow) to flash.
3. Open **Tools > Serial Monitor** at **`115200` baud** to view boot and BLE/USB Serial logs.
4. Pair **`StreamDeckProS3`** over Bluetooth or keep USB connected for the Rust companion, and press **`SW1+SW2`** simultaneously to open **Mode Select**.
