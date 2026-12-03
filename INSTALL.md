# Installation & Setup Guide

## 1. ESP32-S3 Firmware (Arduino IDE)

1. Open `stream_deck_pro_wifi/stream_deck_pro_wifi.ino` in **Arduino IDE**.
2. Install the **esp32** board package (`3.x` / ESP-IDF 5.x) and select **ESP32S3 Dev Module**.
3. Set **USB CDC On Boot** to **Enabled** and **Partition Scheme** to **Default (8M with spiffs)**.
4. Install the required libraries via Library Manager:
   - `NimBLE-Arduino` (`2.x`)
   - `LVGL` (`8.3.x`)
   - `Adafruit SSD1306` & `Adafruit GFX Library`
   - `ArduinoJson` (`7.x` or `6.x`)
5. Connect the ESP32-S3 via USB and click **Upload**.

For detailed board flags and troubleshooting, see [docs/arduino_ide_setup.md](docs/arduino_ide_setup.md).

## 2. Rust Companion Daemon

Requires Rust (`rustup` / `cargo`).

```bash
cd companion
cp config.example.toml config.toml   # optional; defaults work out of the box
cargo run --release
```

The companion automatically scans for the `StreamDeckProS3` BLE device and watches USB Serial (`/dev/cu.usbmodem*` on macOS, `COM*` on Windows).

To run the unit test suite:

```bash
cd companion
cargo test
```

## 3. OBS Studio WebSocket (Optional)

1. In OBS Studio, open **Tools → WebSocket Server Settings**.
2. Enable **WebSocket server** on port `4455` (default).
3. If you set a password, enter it in the Web Config UI under **OBS & Sync Settings** and restart the companion.

## 4. Web Config UI (`http://127.0.0.1:8766`)

While the companion is running, open [http://127.0.0.1:8766](http://127.0.0.1:8766) in your browser:

- **Default Mode Slots (SW1 / SW2):** Set the OLED label, target app name, and optional 32×32 icon.
- **OBS Mode Slots (SW1 / SW2):** Choose the OBS action (`Toggle Record`, `Toggle Stream`, `Toggle Virtual Cam`, `Toggle Replay Buffer`, `Save Replay`), label, and icon.
- **Custom Macro Mode Slots (SW1 / SW2):** Configure `App Launch`, `Open URL`, or `Keyboard Shortcut` (e.g. `cmd+shift+m`) with a label and icon.
- **Icon Upload:** Select any PNG, JPG, or SVG image; the browser converts it in `<canvas>` to a 32×32 1-bit monochrome bitmap (128 bytes base64) with a live preview.
- Click **Save Config** to write `companion/config.toml` and push `slot_config` updates directly to the connected ESP32-S3.
