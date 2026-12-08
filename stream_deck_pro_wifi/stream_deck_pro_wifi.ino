#include <Arduino.h>
#include <Preferences.h>
#include "NimBLEDevice.h"
#include "pins.h"
#include "protocol.h"
#include "device_logic.h"
#include "inputs.h"
#include "ui_lvgl.h"
#include "ble_transport.h"

namespace {

DeckState deck_state;
SyncState sync_state;
NvsDirtyState nvs_dirty;
String serial_rx_buf;
Preferences prefs;

void nvs_load_state() {
    if (!prefs.begin("edeck", true)) return;
    deck_state.mode = static_cast<DeckMode>(prefs.getUChar("mode", static_cast<uint8_t>(DeckMode::Mixer)));
    if (static_cast<uint8_t>(deck_state.mode) >= static_cast<uint8_t>(DeckMode::COUNT)) {
        deck_state.mode = DeckMode::Mixer;
    }
    prefs.getBytes("disp", &deck_state.disp_cfg, sizeof(deck_state.disp_cfg));
    prefs.getBytes("input", &deck_state.input_cfg, sizeof(deck_state.input_cfg));
    prefs.getBytes("slots", deck_state.slots, sizeof(deck_state.slots));
    prefs.end();
}

void nvs_save_dirty(const DeckState& state, bool disp, bool input, bool slots, bool mode, void*) {
    if (!prefs.begin("edeck", false)) return;
    if (disp)  prefs.putBytes("disp", &state.disp_cfg, sizeof(state.disp_cfg));
    if (input) prefs.putBytes("input", &state.input_cfg, sizeof(state.input_cfg));
    if (slots) prefs.putBytes("slots", state.slots, sizeof(state.slots));
    if (mode)  prefs.putUChar("mode", static_cast<uint8_t>(state.mode));
    prefs.end();
}

constexpr uint8_t SELECTABLE_MODE_COUNT = 3;
constexpr DeckMode SELECTABLE_MODES[SELECTABLE_MODE_COUNT] = {
    DeckMode::Mixer,
    DeckMode::Obs,
    DeckMode::Custom
};

bool in_mode_select = false;
uint8_t mode_select_idx = 0;

uint8_t mode_to_select_idx(DeckMode m) {
    if (m == DeckMode::Obs) return 1;
    if (m == DeckMode::Custom) return 2;
    return 0;
}

void transport_send(const String& json) {
    uint32_t now_ms = millis();
    if (ble_host_is_linked(deck_state, now_ms)) {
        ble_transport_send(json);
    } else if (usb_host_is_linked(deck_state, now_ms)) {
        Serial.println(json);
    } else {
        if (ble_transport_is_connected()) {
            ble_transport_send(json);
        }
        Serial.println(json);
    }
}

void hook_send(const String& json, void*) {
    transport_send(json);
}

void hook_hid_consumer(uint16_t usage, void*) {
    ble_hid_send_consumer(usage);
}

void hook_show_overlay(uint8_t channel, const DeckState& state, void*) {
    ui_show_volume_overlay(channel, state);
}

void hook_trigger_bounce(uint8_t channel, bool at_max, void*) {
    ui_trigger_bounce(channel, at_max);
}

void hook_update_ui(const DeckState& state, void*) {
    ui_update_state(state);
}

void hook_set_input_tuning(const InputTuning& tuning, void*) {
    inputs_set_tuning(tuning);
}

uint32_t hook_free_heap(void*) {
    return ESP.getFreeHeap();
}

const DeviceHooks DEVICE_HOOKS = {
    hook_send,
    hook_hid_consumer,
    hook_show_overlay,
    hook_trigger_bounce,
    hook_update_ui,
    hook_set_input_tuning,
    nvs_save_dirty,
    hook_free_heap,
    nullptr,
};

void serial_poll_inbound() {
    while (Serial.available() > 0) {
        char c = static_cast<char>(Serial.read());
        if (c == '\n') {
            serial_rx_buf.trim();
            if (serial_rx_buf.startsWith("{")) {
                handle_inbound(
                    deck_state,
                    nvs_dirty,
                    reinterpret_cast<const uint8_t*>(serial_rx_buf.c_str()),
                    serial_rx_buf.length(),
                    InboundSource::Usb,
                    millis(),
                    DEVICE_HOOKS
                );
            }
            serial_rx_buf = "";
        } else if (serial_rx_buf.length() < BLE_RX_MAX_BYTES) {
            serial_rx_buf += c;
        } else {
            serial_rx_buf = "";
        }
    }
}

void handle_encoder_delta(uint8_t channel, int32_t delta) {
    device_handle_encoder_delta(deck_state, channel, delta, millis(), DEVICE_HOOKS);
}

void handle_btn(const char* target, const char* press) {
    transport_send(build_button_press_json(target, press, deck_state.mode, deck_state.manual));
}

} // namespace

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("\n[Boot] Stream Deck Pro BLE+USB (ESP32-S3)");

    nvs_load_state();
    ui_init();
    inputs_init();
    inputs_set_tuning(deck_state.input_cfg);
    ui_show_status("Bluetooth LE", "StreamDeckProS3");
    ble_transport_init(deck_state);

    ui_update_state(deck_state);
    Serial.println(build_hello_json("stream-deck-pro-s3", FW_VERSION, ESP.getFreeHeap()));
}

void loop() {
    uint32_t now_ms = millis();
    ble_transport_loop(deck_state, nvs_dirty, DEVICE_HOOKS);
    serial_poll_inbound();
    device_tick(deck_state, sync_state, now_ms, "stream-deck-pro-s3", FW_VERSION, DEVICE_HOOKS);
    nvs_flush_if_due(deck_state, nvs_dirty, now_ms, DEVICE_HOOKS);

    InputEvents ev;
    inputs_poll(ev);

    bool any_input = ev.enc1_delta != 0 || ev.enc2_delta != 0 ||
                     ev.enc1_short || ev.enc1_long || ev.enc1_double ||
                     ev.enc2_short || ev.enc2_long || ev.enc2_double ||
                     ev.sw1_short || ev.sw1_long || ev.sw1_double ||
                     ev.sw2_short || ev.sw2_long || ev.sw2_double ||
                     ev.sw_both_pressed;
    if (any_input) {
        ui_wake();
    }

    if (ev.sw_both_pressed) {
        in_mode_select = !in_mode_select;
        if (in_mode_select) {
            mode_select_idx = mode_to_select_idx(deck_state.mode);
            ui_show_mode_select(true, mode_select_idx);
        } else {
            ui_show_mode_select(false, mode_select_idx);
            ui_update_state(deck_state);
        }
        ui_loop();
        return;
    }

    if (in_mode_select) {
        if (ev.enc1_delta != 0) {
            int step = (ev.enc1_delta > 0) ? 1 : -1;
            int next = (static_cast<int>(mode_select_idx) + step) % SELECTABLE_MODE_COUNT;
            if (next < 0) next += SELECTABLE_MODE_COUNT;
            mode_select_idx = static_cast<uint8_t>(next);
            ui_show_mode_select(true, mode_select_idx);
        }
        if (ev.enc2_short) {
            in_mode_select = false;
            deck_state.mode = SELECTABLE_MODES[mode_select_idx];
            deck_state.manual = true;
            nvs_mark_dirty(nvs_dirty, InboundMsgType::ModeChange, millis());
            ui_show_mode_select(false, mode_select_idx);
            ui_update_state(deck_state);
            transport_send(build_mode_override_json(deck_state.manual, deck_state.mode));
        }
        ui_loop();
        return;
    }

    if (ev.enc1_delta != 0) handle_encoder_delta(1, ev.enc1_delta);
    if (ev.enc2_delta != 0) handle_encoder_delta(2, ev.enc2_delta);

    if (ev.enc1_short) {
        device_handle_enc1_short(deck_state, millis(), DEVICE_HOOKS);
    }
    if (ev.enc1_long)   handle_btn("enc1", "long");
    if (ev.enc1_double) handle_btn("enc1", "double");

    if (ev.enc2_short) {
        device_handle_enc2_short(deck_state, millis(), DEVICE_HOOKS);
    }
    if (ev.enc2_long)   handle_btn("enc2", "long");
    if (ev.enc2_double) handle_btn("enc2", "double");

    if (ev.sw1_short)  handle_btn("sw1", "short");
    if (ev.sw1_long)   handle_btn("sw1", "long");
    if (ev.sw1_double) handle_btn("sw1", "double");

    if (ev.sw2_short)  handle_btn("sw2", "short");
    if (ev.sw2_long)   handle_btn("sw2", "long");
    if (ev.sw2_double) handle_btn("sw2", "double");

    ui_loop();
}
