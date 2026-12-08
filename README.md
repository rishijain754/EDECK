# Stream Deck Pro (ESP32-S3 + Rust Companion)

Dual-OLED hardware controller powered by an **ESP32-S3-DevKitC-1** and a cross-platform **Rust companion daemon** over **BLE (NimBLE GATT + HID)** and **USB Serial**.

## Hardware Summary

- **MCU:** ESP32-S3-DevKitC-1
- **Displays:** 2× 128×64 SSD1306 I²C OLEDs (`0x3C` on `Wire` `GPIO8/9` and `Wire1` `GPIO10/11`)
- **Encoders:** 2× hardware PCNT quadrature rotary encoders with push switches (`ENC1`, `ENC2`)
- **Buttons:** 2× momentary tactile switches (`SW1`, `SW2`)

See [docs/pinout.md](docs/pinout.md) for the full GPIO mapping and [docs/architecture.html](docs/architecture.html) for the system architecture diagram.

- **Host Liveness & Sync:** The firmware sends `ping` every 2s and expects `pong` from the companion. Until the companion responds with real channel state, OLED volume views show `--` (and fall back to native BLE HID keys after 6s without a host response). When both BLE and USB Serial are connected, BLE takes priority and events are deduplicated by `seq`.

## Multi-Mode UX

- **Idle View & Transient Volume Overlay:** Both OLEDs display their assigned slot's 32×32 monochrome icon and label. Rotating `ENC1` or `ENC2` shows a volume bar + percentage overlay on that OLED for 1.5s, then auto-restores the idle slot view.
- **`SW1 + SW2` Mode Select:** Pressing `SW1` and `SW2` together (within 80ms) opens the dual-OLED Mode Select screen (OLED 1 shows the highlighted mode icon/name; OLED 2 shows the scrollable list: **Default**, **OBS**, **Custom**). Rotate `ENC1` to scroll, press `ENC2` to confirm, or press `SW1 + SW2` again to cancel.
- **Default Mode (`mixer`):**
  - `ENC1`: Master volume (+ mute on press)
  - `ENC2`: Individual app volume (`select_mixer` next app on press)
  - `SW1` / `SW2`: Launch or focus configured Slot 1 / Slot 2 applications
- **OBS Mode (`obs`):**
  - `ENC1`: OBS Desktop Audio (+ mute on press)
  - `ENC2`: OBS Mic Gain (+ mute on press)
  - `SW1` / `SW2`: Configurable OBS actions (default: Toggle Record / Toggle Stream)
- **Custom Macro Mode (`custom`):**
  - `SW1` / `SW2`: Execute user-configured macros (App Launch, Open URL, or Keyboard Shortcut via macOS `osascript`/System Events) with custom 32×32 1-bit icons uploaded in the Web Config UI.

See [docs/modes_ux_diagram.html](docs/modes_ux_diagram.html) for a visual UX overview.

## Repository Layout

```text
├── stream_deck_pro_wifi/   # ESP32-S3 Arduino IDE firmware sketch
├── companion/              # Rust companion daemon + Web Config UI (127.0.0.1:8766)
├── protocol/               # Shared JSON protocol schema (schema.json)
├── docs/                   # Pinout, Arduino IDE setup, protocol & architecture diagrams
├── INSTALL.md              # Step-by-step setup guide
└── handout.md              # Project status & teammate handout
```

## Documentation

- **[INSTALL.md](INSTALL.md)** — Setup instructions for Arduino IDE, Rust companion, OBS WebSocket, and Web Config UI
- **[handout.md](handout.md)** — Current project status, verified checks, and pending hardware tests
- **[docs/arduino_ide_setup.md](docs/arduino_ide_setup.md)** — Arduino IDE board & library configuration
- **[docs/pinout.md](docs/pinout.md)** — ESP32-S3 GPIO pinout
- **[docs/protocol.md](docs/protocol.md)** & **[protocol/schema.json](protocol/schema.json)** — JSON protocol specification
