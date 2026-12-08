# Stream Deck Pro WiFi — WebSocket Protocol Specification

This document describes the JSON-over-WebSocket protocol used between the **ESP32-S3 controller** and the **PC companion service**. The formal machine-readable schema is defined in [schema.json](file:///Users/rishijain/Documents/Arduino/stream-deck-pro-wifi/protocol/schema.json).

## Transport & Discovery

- **Protocol**: JSON text frames over WebSocket (RFC 6455)
- **Endpoint**: `ws://<host>:8765/ws`
- **Service Discovery (mDNS / DNS-SD)**: `_streamdeck._tcp.local` on port `8765`
- **Fallback**: Manual host/IP configured via the ESP32 WiFiManager captive portal (`StreamDeck-Setup`)

### Connection Lifecycle & Liveness

1. Transport is newline-delimited JSON (`\n`-terminated) over **BLE GATT NUS** (primary) or **USB Serial** (secondary fallback). When both are active, BLE wins on the firmware and the companion ignores secondary Serial events and deduplicates by optional monotonic `seq`.
2. Immediately upon connecting (and whenever the host link transitions from unlinked to linked), the ESP32-S3 sends `hello` (with `proto: 2`, `free_heap`, and `seq`) and retries every `2000 ms` (up to 5 attempts) until both encoder channels receive a real value (`synced = true`). Until synced, the OLEDs display `--`.
3. The PC companion replies to `hello` with the full state: `mode_change`, `mixer_list`, `display_cfg`, `input_cfg`, and `slot_config` (6 slots).
4. Keepalive & link detection: the ESP32-S3 sends `ping` every `2000 ms`, and the companion replies `pong` on the same transport. Any valid inbound JSON stamps `host_last_rx_ms`; if no valid message arrives for `6000 ms` (`HOST_LINK_TIMEOUT_MS`), the host is considered unlinked and native BLE HID Consumer Control fallback re-enables.

## Modes & Input Semantics

| Mode | Description | Encoder 1 (`enc1`) | Encoder 2 (`enc2`) |
|---|---|---|---|
| `mixer` | Active PC audio mixer + Master | Active app/mixer volume | Master volume |
| `spotify` | Spotify-focused control | Spotify volume | Master volume |
| `obs` | OBS Studio WebSocket v5 | Desktop Audio gain | Mic/Aux gain |
| `system` | System controls | Master volume | Display brightness |

- **Auto Mode (`manual: false`)**: The PC companion tracks the foreground application and switches modes automatically (`mixer`, `spotify`, `obs`). Short-pressing `sw1`/`sw2` sends `select_mixer` (`prev`/`next`) to cycle through active PC audio mixers.
- **Manual Override (`manual: true`)**: Long-pressing `sw1` or `sw2` (`2000 ms`) toggles manual override (`mode_override`). While in manual mode, short-pressing `sw1`/`sw2` cycles through `mixer` → `spotify` → `obs` → `system`.
- **Encoder Pushbuttons (`enc1`, `enc2`)**: Short-pressing `enc1` or `enc2` sends `button_press` to toggle mute on the corresponding channel.

---

## PC → ESP32 Messages

### `mode_change`

Sent when the active mode changes, on initial connection, or when manual override / mixer selection updates both channels.

| Field | Type | Description |
|---|---|---|
| `type` | `"mode_change"` | Message discriminator |
| `mode` | `"mixer" \| "spotify" \| "obs" \| "system"` | Active mode |
| `manual` | `boolean` | `true` if manual mode override is active |
| `enc1` | `object` | `{ id, label, value (0..100), muted, icon }` |
| `enc2` | `object` | `{ id, label, value (0..100), muted, icon }` |
| `mixer_index` | `integer` | Zero-based index of the active mixer |
| `mixer_count` | `integer` | Total number of available mixers |

```json
{
  "type": "mode_change",
  "mode": "mixer",
  "manual": false,
  "enc1": {
    "id": "chrome",
    "label": "Chrome",
    "value": 72,
    "muted": false,
    "icon": "chrome"
  },
  "enc2": {
    "id": "master",
    "label": "Master",
    "value": 85,
    "muted": false,
    "icon": "speaker"
  },
  "mixer_index": 0,
  "mixer_count": 3
}
```

### `vol_update`

Sent when a single channel's volume, brightness, or mute state changes on the PC (e.g. from the 250 ms PC sync loop or in response to `input_delta`).

| Field | Type | Description |
|---|---|---|
| `type` | `"vol_update"` | Message discriminator |
| `channel` | `1 \| 2` | Target encoder channel (`1` = `enc1`, `2` = `enc2`) |
| `value` | `integer` (`0..100`) | Updated percentage |
| `muted` | `boolean` | Mute state |
| `app` | `string` | Display label for the channel |
| `icon` | `string` | Icon identifier (e.g. `speaker`, `spotify`, `chrome`, `obs`, `brightness`, `mic`, `app`) |

```json
{
  "type": "vol_update",
  "channel": 1,
  "value": 64,
  "muted": false,
  "app": "Spotify",
  "icon": "spotify"
}
```

### `mixer_list`

Sent when the set of active PC audio sessions/mixers changes or is requested.

| Field | Type | Description |
|---|---|---|
| `type` | `"mixer_list"` | Message discriminator |
| `mixers` | `array` | Array of `{ id, name, value (0..100), muted, icon }` |
| `active_index` | `integer` | Zero-based index of the currently active mixer |

```json
{
  "type": "mixer_list",
  "mixers": [
    { "id": "spotify", "name": "Spotify", "value": 64, "muted": false, "icon": "spotify" },
    { "id": "chrome", "name": "Chrome", "value": 80, "muted": false, "icon": "chrome" }
  ],
  "active_index": 0
}
```

### `pong`

Heartbeat reply to an ESP32 `ping`.

```json
{
  "type": "pong"
}
```

---

## ESP32 → PC Messages

### `hello`

Sent immediately after the WebSocket connection opens.

| Field | Type | Description |
|---|---|---|
| `type` | `"hello"` | Message discriminator |
| `device` | `string` | Device identifier (e.g. `"stream-deck-pro-s3"`) |
| `fw` | `string` | Firmware version string (e.g. `"1.3.0"`) |
| `proto` | `integer` | Optional protocol version (`2`) |
| `free_heap` | `integer` | Optional free heap in bytes |
| `seq` | `integer` | Optional monotonic sequence number for transport deduplication |

```json
{
  "type": "hello",
  "device": "esp32-s3-streamdeck",
  "fw": "1.0.0"
}
```

### `input_delta`

Sent when a rotary encoder is turned.

| Field | Type | Description |
|---|---|---|
| `type` | `"input_delta"` | Message discriminator |
| `channel` | `1 \| 2` | Encoder channel (`1` or `2`) |
| `delta` | `integer` | Signed detent delta (positive = clockwise, negative = counter-clockwise) |
| `mode` | `"mixer" \| "spotify" \| "obs" \| "system"` | Current mode on the ESP32 |
| `manual` | `boolean` | Current manual override state |

```json
{
  "type": "input_delta",
  "channel": 1,
  "delta": 2,
  "mode": "mixer",
  "manual": false
}
```

### `button_press`

Sent when an encoder pushbutton or momentary switch is pressed.

| Field | Type | Description |
|---|---|---|
| `type` | `"button_press"` | Message discriminator |
| `target` | `"enc1" \| "enc2" \| "sw1" \| "sw2"` | Physical button that triggered the event |
| `press` | `"short" \| "long"` | Press duration classification (`long` = 2000 ms) |
| `mode` | `"mixer" \| "spotify" \| "obs" \| "system"` | Current mode on the ESP32 |
| `manual` | `boolean` | Current manual override state |

```json
{
  "type": "button_press",
  "target": "enc1",
  "press": "short",
  "mode": "mixer",
  "manual": false
}
```

### `mode_override`

Sent when the user toggles manual override or explicitly changes mode on the ESP32.

| Field | Type | Description |
|---|---|---|
| `type` | `"mode_override"` | Message discriminator |
| `manual` | `boolean` | New manual override state |
| `mode` | `"mixer" \| "spotify" \| "obs" \| "system"` | Selected mode |

```json
{
  "type": "mode_override",
  "manual": true,
  "mode": "obs"
}
```

### `select_mixer`

Sent to cycle to the next/previous mixer or jump to a specific mixer index. Provide either `direction` or `index`.

| Field | Type | Description |
|---|---|---|
| `type` | `"select_mixer"` | Message discriminator |
| `direction` | `"next" \| "prev"` | Relative mixer step (optional if `index` is provided) |
| `index` | `integer` | Zero-based target mixer index (optional if `direction` is provided) |

```json
{
  "type": "select_mixer",
  "direction": "next"
}
```

### `ping`

Heartbeat request sent periodically by the ESP32 to verify connection liveness.

```json
{
  "type": "ping"
}
```
