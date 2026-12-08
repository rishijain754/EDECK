#include <Arduino.h>
#include <Preferences.h>
#include "NimBLEDevice.h"
#include "pins.h"
#include "protocol.h"
#include "inputs.h"
#include "ui_lvgl.h"
#include "ble_transport.h"

namespace {

DeckState deck_state;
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

void nvs_save_for_msg(InboundMsgType msg_type) {
    if (!prefs.begin("edeck", false)) return;
    if (msg_type == InboundMsgType::DisplayCfg) {
        prefs.putBytes("disp", &deck_state.disp_cfg, sizeof(deck_state.disp_cfg));
    } else if (msg_type == InboundMsgType::InputCfg) {
        prefs.putBytes("input", &deck_state.input_cfg, sizeof(deck_state.input_cfg));
    } else if (msg_type == InboundMsgType::SlotConfig) {
        prefs.putBytes("slots", deck_state.slots, sizeof(deck_state.slots));
    } else if (msg_type == InboundMsgType::ModeChange) {
        prefs.putUChar("mode", static_cast<uint8_t>(deck_state.mode));
    }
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
    ble_transport_send(json);
    Serial.println(json);
}

void serial_poll_inbound() {
    while (Serial.available() > 0) {
        char c = static_cast<char>(Serial.read());
        if (c == '\n') {
            serial_rx_buf.trim();
            if (serial_rx_buf.startsWith("{")) {
                InboundMsgType msg_type = InboundMsgType::Unknown;
                uint8_t updated_ch = 0;
                if (parse_inbound_json(
                        reinterpret_cast<const uint8_t*>(serial_rx_buf.c_str()),
                        serial_rx_buf.length(),
                        msg_type,
                        deck_state,
                        updated_ch
                    )) {
                    deck_state.usb_connected = true;
                    deck_state.ws_connected = true;
                    nvs_save_for_msg(msg_type);
                    if (msg_type == InboundMsgType::InputCfg) {
                        inputs_set_tuning(deck_state.input_cfg);
                    } else if (msg_type != InboundMsgType::Pong) {
                        ui_update_state(deck_state);
                    }
                }
            }
            serial_rx_buf = "";
        } else if (serial_rx_buf.length() < 2048) {
            serial_rx_buf += c;
        } else {
            serial_rx_buf = "";
        }
    }
}

void handle_encoder_delta(uint8_t channel, int32_t delta) {
    if (delta == 0) return;

    ChannelState& ch = (channel == 2) ? deck_state.enc2 : deck_state.enc1;

    if ((ch.value == 0 && delta < 0) || (ch.value == 100 && delta > 0)) {
        ui_show_volume_overlay(channel, deck_state);
        ui_trigger_bounce(channel, delta > 0);
    } else {
        int step = (channel == 2) ? deck_state.input_cfg.enc2_step : deck_state.input_cfg.enc1_step;
        int next_val = constrain(static_cast<int>(ch.value) + delta * step, 0, 100);
        ch.value = static_cast<uint8_t>(next_val);
        ui_show_volume_overlay(channel, deck_state);
    }

    // Native BLE HID fallback so Volume/Brightness work directly when paired in macOS Bluetooth
    if (deck_state.mode == DeckMode::System && channel == 1) {
        ble_hid_send_consumer(delta > 0 ? 0x006F : 0x0070); // Brightness Up / Down
    } else if (channel == 1 || deck_state.mode == DeckMode::System) {
        ble_hid_send_consumer(delta > 0 ? 0x00E9 : 0x00EA); // Volume Up / Down
    }

    transport_send(build_input_delta_json(channel, delta, deck_state.mode, deck_state.manual));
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
    Serial.println(build_hello_json("stream-deck-pro-s3", "1.3.0", ESP.getFreeHeap()));
}

void loop() {
    ble_transport_loop(deck_state);
    serial_poll_inbound();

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
        deck_state.enc1.muted = !deck_state.enc1.muted;
        ui_show_volume_overlay(1, deck_state);
        ble_hid_send_consumer(0x00E2); // HID Mute
        transport_send(build_button_press_json("enc1", "short", deck_state.mode, deck_state.manual));
    }
    if (ev.enc1_long)   handle_btn("enc1", "long");
    if (ev.enc1_double) handle_btn("enc1", "double");

    if (ev.enc2_short) {
        if (deck_state.mode == DeckMode::Mixer) {
            ui_show_volume_overlay(2, deck_state);
            transport_send(build_select_mixer_json("next"));
        } else {
            deck_state.enc2.muted = !deck_state.enc2.muted;
            ui_show_volume_overlay(2, deck_state);
            handle_btn("enc2", "short");
        }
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
