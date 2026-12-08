#include "Arduino.h"
#include "pins.h"
#include "protocol.h"
#include "device_logic.h"
#include "inputs.cpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static void test_decode_base64() {
    // 128 zero bytes -> 172 'A's + "==" (Wait: 128*4/3 = 170.66 -> 171 base64 chars + "=")
    std::string b64_128(171, 'A');
    b64_128.push_back('=');
    uint8_t out[128] = {};
    assert(decode_base64(b64_128.c_str(), out, sizeof(out)) == 128);

    // Too short
    assert(decode_base64("AAAA", out, sizeof(out)) == 3);
    // Too long (>128 bytes)
    std::string b64_129(172, 'A');
    assert(decode_base64(b64_129.c_str(), out, sizeof(out)) == 0);
    // Invalid char
    assert(decode_base64("AAA!", out, sizeof(out)) == 0);
    // Padding variants
    assert(decode_base64("QUI=", out, sizeof(out)) == 2 && out[0] == 'A' && out[1] == 'B');
    assert(decode_base64("QUJD", out, sizeof(out)) == 3 && out[2] == 'C');
}

static void test_parse_inbound_json() {
    DeckState st;
    InboundMsgType mt = InboundMsgType::Unknown;
    uint8_t ch = 0;

    // 1. mode_change + clamping + oversize string truncation
    std::string long_label(80, 'Z');
    std::string mc = std::string(R"({"type":"mode_change","mode":"obs","manual":true,"mixer_index":2,"mixer_count":5,"enc1":{"id":"m","label":")") +
                     long_label + R"(","value":150,"muted":true,"icon":"obs"},"enc2":{"id":"x","label":"Mic","value":-10,"muted":false,"icon":"mic"}})";
    assert(parse_inbound_json(reinterpret_cast<const uint8_t*>(mc.data()), mc.size(), mt, st, ch, 1000));
    assert(mt == InboundMsgType::ModeChange);
    assert(st.mode == DeckMode::Obs);
    assert(st.manual == true);
    assert(st.enc1.value == 100 && st.enc1.synced && st.enc1.muted);
    assert(strlen(st.enc1.label) == sizeof(st.enc1.label) - 1);
    assert(st.enc2.value == 0 && st.enc2.synced && !st.enc2.muted);
    assert(st.host_seen && st.host_last_rx_ms == 1000);

    // 2. vol_update
    const char* vu = R"({"type":"vol_update","channel":2,"value":42,"muted":false,"app":"Spotify","icon":"spotify"})";
    assert(parse_inbound_json(reinterpret_cast<const uint8_t*>(vu), strlen(vu), mt, st, ch, 1100));
    assert(mt == InboundMsgType::VolUpdate && ch == 2 && st.enc2.value == 42 && strcmp(st.enc2.label, "Spotify") == 0);

    // 3. mixer_list
    const char* ml = R"({"type":"mixer_list","active_index":1,"mixers":[{"id":"a","name":"A","value":10,"muted":false,"icon":"app"},{"id":"b","name":"B","value":77,"muted":true,"icon":"chrome"}]})";
    assert(parse_inbound_json(reinterpret_cast<const uint8_t*>(ml), strlen(ml), mt, st, ch, 1200));
    assert(mt == InboundMsgType::MixerList && st.enc2.value == 77 && st.enc2.muted);

    // 4. slot_config
    std::string b64_128(171, 'A'); b64_128.push_back('=');
    std::string sc = std::string(R"({"type":"slot_config","mode":"custom","slot":1,"label":"Macro","bitmap":")") + b64_128 + R"("})";
    assert(parse_inbound_json(reinterpret_cast<const uint8_t*>(sc.data()), sc.size(), mt, st, ch, 1300));
    assert(mt == InboundMsgType::SlotConfig && st.slots[static_cast<size_t>(DeckMode::Custom)][0].has_bitmap);

    // 5. display_cfg & input_cfg & pong
    const char* dc = R"({"type":"display_cfg","theme":"retro","layout1":"h_slider","layout2":"v_bar","invert1":true,"invert2":false,"overlay_ms":9999,"dim_sec":30,"off_sec":120,"pixel_shift":false})";
    assert(parse_inbound_json(reinterpret_cast<const uint8_t*>(dc), strlen(dc), mt, st, ch, 1400));
    assert(mt == InboundMsgType::DisplayCfg && st.disp_cfg.overlay_ms == 5000 && st.disp_cfg.layout1 == OledLayout::HSlider);

    const char* ic = R"({"type":"input_cfg","debounce_ms":1,"long_ms":500,"dbl_ms":200,"enc1_step":5,"enc2_step":50,"enc1_invert":true,"enc2_invert":false,"enc_accel":false})";
    assert(parse_inbound_json(reinterpret_cast<const uint8_t*>(ic), strlen(ic), mt, st, ch, 1500));
    assert(mt == InboundMsgType::InputCfg && st.input_cfg.debounce_ms == 5 && st.input_cfg.enc2_step == 20);

    const char* pg = R"({"type":"pong"})";
    assert(parse_inbound_json(reinterpret_cast<const uint8_t*>(pg), strlen(pg), mt, st, ch, 1600));
    assert(mt == InboundMsgType::Pong && st.host_last_rx_ms == 1600);

    // 6. Malformed JSON & wrong types
    const char* bad = R"({"type":"mode_change",)";
    assert(!parse_inbound_json(reinterpret_cast<const uint8_t*>(bad), strlen(bad), mt, st, ch, 1700));
}

static void test_nvs_debounce_and_ui_redraw_count() {
    struct Ctx {
        int nvs_writes = 0;
        int slots_writes = 0;
        int ui_updates = 0;
    } ctx;

    DeviceHooks hooks{};
    hooks.ctx = &ctx;
    hooks.nvs_save = [](const DeckState&, bool, bool, bool slots, bool, void* c) {
        auto* p = static_cast<Ctx*>(c);
        p->nvs_writes++;
        if (slots) p->slots_writes++;
    };
    hooks.update_ui = [](const DeckState&, void* c) {
        static_cast<Ctx*>(c)->ui_updates++;
    };

    DeckState st;
    NvsDirtyState dirty;
    const char* sc = R"({"type":"slot_config","mode":"custom","slot":1,"label":"M","bitmap":""})";
    for (int i = 0; i < 6; i++) {
        assert(handle_inbound(st, dirty, reinterpret_cast<const uint8_t*>(sc), strlen(sc), InboundSource::Ble, 100 + i * 50, hooks));
    }
    nvs_flush_if_due(st, dirty, 500, hooks);
    assert(ctx.nvs_writes == 0);
    nvs_flush_if_due(st, dirty, 100 + 5 * 50 + NVS_DEBOUNCE_MS, hooks);
    assert(ctx.nvs_writes == 1 && ctx.slots_writes == 1);

    // N USB pong messages -> ui_update_state called only once (on first connect)
    ctx.ui_updates = 0;
    const char* pg = R"({"type":"pong"})";
    for (int i = 0; i < 10; i++) {
        assert(handle_inbound(st, dirty, reinterpret_cast<const uint8_t*>(pg), strlen(pg), InboundSource::Usb, 3000 + i * 100, hooks));
    }
    assert(ctx.ui_updates == 1);
}

static void test_buttons_and_chord_with_wraparound() {
    uint32_t base = 0xFFFFFF00u;
    sim_set_millis(base);
    sim_set_pin(PIN_SW1, HIGH);
    sim_set_pin(PIN_SW2, HIGH);
    sim_set_pin(PIN_ENC1_SW, HIGH);
    sim_set_pin(PIN_ENC2_SW, HIGH);
    inputs_init();

    InputTuning tuning;
    tuning.debounce_ms = 20;
    tuning.long_ms = 600;
    tuning.dbl_ms = 250;
    inputs_set_tuning(tuning);

    InputEvents ev;
    // Chord: SW1 + SW2 pressed within 50ms across millis() wraparound
    sim_set_pin(PIN_SW1, LOW);
    inputs_poll(ev);
    sim_set_millis(base + 30);
    inputs_poll(ev); // SW1 stable LOW
    sim_set_pin(PIN_SW2, LOW);
    inputs_poll(ev);
    sim_set_millis(base + 60);
    inputs_poll(ev); // SW2 stable LOW -> chord fires!
    assert(ev.sw_both_pressed);

    // Release both -> individual short/long must be suppressed
    sim_set_pin(PIN_SW1, HIGH);
    sim_set_pin(PIN_SW2, HIGH);
    sim_set_millis(base + 120);
    inputs_poll(ev);
    sim_set_millis(base + 500);
    inputs_poll(ev);
    assert(!ev.sw1_short && !ev.sw2_short && !ev.sw1_long && !ev.sw2_long);
}

static void dump_golden_json() {
    printf("GOLDEN_JSON:%s\n", build_hello_json("stream-deck-pro-s3", FW_VERSION, 180000, 1).c_str());
    printf("GOLDEN_JSON:%s\n", build_input_delta_json(1, 2, DeckMode::Mixer, false, 2).c_str());
    printf("GOLDEN_JSON:%s\n", build_button_press_json("sw1", "double", DeckMode::Custom, true, 3).c_str());
    printf("GOLDEN_JSON:%s\n", build_mode_override_json(true, DeckMode::Obs, 4).c_str());
    printf("GOLDEN_JSON:%s\n", build_select_mixer_json("next", 5).c_str());
    printf("GOLDEN_JSON:%s\n", build_ping_json(6).c_str());
}

int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "--golden") == 0) {
        dump_golden_json();
        return 0;
    }
    test_decode_base64();
    test_parse_inbound_json();
    test_nvs_debounce_and_ui_redraw_count();
    test_buttons_and_chord_with_wraparound();
    printf("All C++ firmware unit tests PASSED (4/4 suites)\n");
    return 0;
}
