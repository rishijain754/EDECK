# Stream Deck Pro (ESP32-S3 + Rust Companion) — Project Handout

## 1. Everything Built & Changed

### Repository Consolidation
- Consolidated the Arduino IDE firmware into [stream_deck_pro_wifi/](stream_deck_pro_wifi/) inside this single repository.
- Removed the stale PlatformIO `firmware/` folder and dead `companion/src/ws_server.rs`.
- Added [.gitignore](.gitignore), [README.md](README.md), and [INSTALL.md](INSTALL.md).

### ESP32-S3 Firmware ([stream_deck_pro_wifi/](stream_deck_pro_wifi/))
- **[inputs.h](stream_deck_pro_wifi/inputs.h) / [inputs.cpp](stream_deck_pro_wifi/inputs.cpp):** Hardware PCNT quadrature encoders (`driver/pulse_cnt.h`), debounced short/long presses, and `sw_both_pressed` chord detection (<=80ms window) that suppresses individual `sw1_short`/`sw2_short`/`sw1_long`/`sw2_long` events.
- **[protocol.h](stream_deck_pro_wifi/protocol.h):** Supports `DeckMode::Custom` (`"custom"`), `"default"`/`"mixer"` mapping, `SlotConfig` per-mode storage (label + 128-byte bitmap), and bounds-checked base64 `slot_config` parsing.
- **[ui_lvgl.h](stream_deck_pro_wifi/ui_lvgl.h) / [ui_lvgl.cpp](stream_deck_pro_wifi/ui_lvgl.cpp):** Dual 128×64 SSD1306 LVGL 8.3 driver with idle 32×32 slot icon + label view, 1.5s transient volume bar overlay (`ui_show_volume_overlay`), and dual-OLED Mode Select UI (`ui_show_mode_select` for Default / OBS / Custom).
- **[stream_deck_pro_wifi.ino](stream_deck_pro_wifi/stream_deck_pro_wifi.ino):** `sw_both_pressed` toggles Mode Select (`ENC1` scroll, `ENC2` press confirm -> `mode_override`, `sw_both_pressed` cancel); Default mode (`SW1`/`SW2` `button_press`, `ENC1` master + mute, `ENC2` app vol + `select_mixer` next); OBS & Custom modes (`button_press`, `input_delta`, transient volume overlay).
- **[ble_transport.cpp](stream_deck_pro_wifi/ble_transport.cpp):** NimBLE GATT Nordic UART Service (`StreamDeckProS3`) + BLE HID Consumer Control (`0x1812`).

### Rust Companion ([companion/](companion/)) & Protocol ([protocol/schema.json](protocol/schema.json))
- **[src/protocol.rs](companion/src/protocol.rs) & [protocol/schema.json](protocol/schema.json):** Added `Mode::Custom` (`"custom"`) and outbound `ServerMessage::SlotConfig` (`{"type":"slot_config","mode":"default|obs|custom","slot":1|2,"label":"...","bitmap":"<base64 128B>"}`).
- **[src/obs.rs](companion/src/obs.rs):** Added `toggle_record`, `toggle_stream`, and `execute_action` for configurable OBS `SW1`/`SW2` actions alongside Desktop Audio & Mic gain/mute.
- **[src/web_config.rs](companion/src/web_config.rs):** Local HTTP dashboard (`http://127.0.0.1:8766`) with UI + API for Default slots, OBS slots, and Custom Macros (`app` / `url` / `hotkey` via macOS `osascript`/System Events), browser `<canvas>` PNG/JPG/SVG -> 32×32 1-bit monochrome (128-byte base64) converter + live preview, and immediate `slot_config` broadcast on save.
- **[src/main.rs](companion/src/main.rs):** Wired Default, OBS, and Custom modes, `select_mixer` on `ENC2` press in Default mode, and `slot_config` broadcast on `hello` handshake.

---

## 2. What Is Verified
- **Rust Companion Build & Tests:** `cargo check` and `cargo test` in `companion/` pass (**16/16 tests passed**, 0 failed), covering protocol roundtrips (`slot_config`, `custom` mode), AppleScript hotkey generation, slot config message generation, HTTP `Content-Length` parsing, and BLE framing.
- **Cross-File Protocol & Async Safety Review:** Verified JSON compatibility between `protocol.h` and `companion/src/protocol.rs`, 128-byte base64 bounds checking on ESP32, 1.5s transient volume overlay timer wraparound safety, and no `std::sync::MutexGuard` held across `.await` in Rust.

---

## 3. Pending Hardware Upload & Testing
1. **Arduino IDE Upload & Firmware Compile:** `arduino-cli` was not installed in the build environment, so the latest multi-mode firmware changes in `stream_deck_pro_wifi/` need to be compiled and flashed in Arduino IDE.
2. **Physical Hardware Verification:** Test `NimBLE-Arduino` v2.x `StreamDeckProS3` advertising, `SW1+SW2` Mode Select chord, 1.5s transient volume overlay, and 32×32 custom `slot_config` bitmaps on the dual OLEDs.
3. **Windows Untested:** `audio/windows.rs` and `app_tracker/windows.rs` (and Windows hotkey support) have not been compiled or tested on Windows.
4. **OBS Config Hot-Reload:** Saving new OBS host/port/password in `http://127.0.0.1:8766` updates `config.toml`, but `ObsClient` still requires a companion restart to reconnect with new credentials.
