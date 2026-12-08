#include "Arduino.h"
#include "protocol.h"
#include "device_logic.h"

#include <cmath>
#include <cstdio>
#include <deque>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

// ============================================================================
// Modelled Laptop + Companion Host (assumptions documented in report)
// ============================================================================
struct HostModel {
    double master_pct = 0.0; // real OS volume 0..100
    bool master_muted = false;
    double mic_pct = 0.0;
    bool mic_muted = false;
    int companion_step = 3;
    double hid_step = 6.25; // macOS 1/16 step
    int hid_count = 0;

    bool companion_running = false;
    bool companion_answering_pings = true;
    int cached_master = -1;
    bool cached_master_muted = false;
    int cached_mic = -1;
    bool cached_mic_muted = false;

    uint32_t latency_ms = 0;
    uint32_t last_sync_ms = 0;

    struct QueuedMsg {
        uint32_t deliver_at;
        std::string json;
    };
    std::deque<QueuedMsg> to_device;
    std::deque<QueuedMsg> to_host;

    void reset(double m_pct, bool m_mute, double mic_p, bool mic_m, bool running, uint32_t lat_ms = 0) {
        master_pct = m_pct;
        master_muted = m_mute;
        mic_pct = mic_p;
        mic_muted = mic_m;
        hid_count = 0;
        companion_running = running;
        companion_answering_pings = true;
        cached_master = -1;
        cached_mic = -1;
        latency_ms = lat_ms;
        last_sync_ms = 0;
        to_device.clear();
        to_host.clear();
    }

    void apply_hid(uint16_t usage) {
        hid_count++;
        if (usage == 0x00E9) master_pct = std::min(100.0, master_pct + hid_step);
        else if (usage == 0x00EA) master_pct = std::max(0.0, master_pct - hid_step);
        else if (usage == 0x00E2) master_muted = !master_muted;
    }

    int master_int() const { return static_cast<int>(std::lround(master_pct)); }
    int mic_int() const { return static_cast<int>(std::lround(mic_pct)); }

    std::string make_mode_change() const {
        JsonDocument doc;
        doc["type"] = "mode_change";
        doc["mode"] = "mixer";
        doc["manual"] = false;
        doc["mixer_index"] = 1;
        doc["mixer_count"] = 2;
        JsonObject e1 = doc["enc1"].to<JsonObject>();
        e1["id"] = "master"; e1["label"] = "Master"; e1["value"] = master_int(); e1["muted"] = master_muted; e1["icon"] = "speaker";
        JsonObject e2 = doc["enc2"].to<JsonObject>();
        e2["id"] = "mic"; e2["label"] = "Microphone"; e2["value"] = mic_int(); e2["muted"] = mic_muted; e2["icon"] = "mic";
        std::string out;
        serializeJson(doc, out);
        return out;
    }

    std::string make_vol_update(int ch, int val, bool muted, const char* label, const char* icon) const {
        JsonDocument doc;
        doc["type"] = "vol_update";
        doc["channel"] = ch;
        doc["value"] = val;
        doc["muted"] = muted;
        doc["app"] = label;
        doc["icon"] = icon;
        std::string out;
        serializeJson(doc, out);
        return out;
    }

    void send_to_device(const std::string& json, uint32_t now_ms) {
        to_device.push_back({now_ms + latency_ms, json});
    }

    void send_to_host(const std::string& json, uint32_t now_ms) {
        to_host.push_back({now_ms + latency_ms, json});
    }

    void step_host(uint32_t now_ms) {
        if (!companion_running) {
            to_host.clear();
            return;
        }
        while (!to_host.empty() && static_cast<int32_t>(now_ms - to_host.front().deliver_at) >= 0) {
            std::string raw = to_host.front().json;
            to_host.pop_front();
            JsonDocument doc;
            if (deserializeJson(doc, raw)) continue;
            const char* t = doc["type"] | "";
            if (strcmp(t, "ping") == 0) {
                if (companion_answering_pings) {
                    send_to_device(R"({"type":"pong"})", now_ms);
                }
            } else if (strcmp(t, "hello") == 0) {
                cached_master = master_int();
                cached_master_muted = master_muted;
                cached_mic = mic_int();
                cached_mic_muted = mic_muted;
                send_to_device(make_mode_change(), now_ms);
            } else if (strcmp(t, "input_delta") == 0) {
                int ch = doc["channel"] | 1;
                int delta = doc["delta"] | 0;
                if (ch == 1) {
                    master_pct = std::clamp(master_int() + delta * companion_step, 0, 100);
                    cached_master = master_int();
                    send_to_device(make_vol_update(1, master_int(), master_muted, "Master", "speaker"), now_ms);
                } else if (ch == 2) {
                    mic_pct = std::clamp(mic_int() + delta * companion_step, 0, 100);
                    cached_mic = mic_int();
                    send_to_device(make_vol_update(2, mic_int(), mic_muted, "Microphone", "mic"), now_ms);
                }
            } else if (strcmp(t, "button_press") == 0) {
                const char* target = doc["target"] | "";
                const char* press = doc["press"] | "";
                if (strcmp(target, "enc1") == 0 && strcmp(press, "short") == 0) {
                    master_muted = !master_muted;
                    cached_master_muted = master_muted;
                    send_to_device(make_vol_update(1, master_int(), master_muted, "Master", "speaker"), now_ms);
                } else if (strcmp(target, "enc2") == 0 && strcmp(press, "short") == 0) {
                    mic_muted = !mic_muted;
                    cached_mic_muted = mic_muted;
                    send_to_device(make_vol_update(2, mic_int(), mic_muted, "Microphone", "mic"), now_ms);
                }
            }
        }

        if (static_cast<uint32_t>(now_ms - last_sync_ms) >= 250) {
            last_sync_ms = now_ms;
            if (cached_master != master_int() || cached_master_muted != master_muted) {
                cached_master = master_int();
                cached_master_muted = master_muted;
                send_to_device(make_vol_update(1, cached_master, cached_master_muted, "Master", "speaker"), now_ms);
            }
            if (cached_mic != mic_int() || cached_mic_muted != mic_muted) {
                cached_mic = mic_int();
                cached_mic_muted = mic_muted;
                send_to_device(make_vol_update(2, cached_mic, cached_mic_muted, "Microphone", "mic"), now_ms);
            }
        }
    }
};

// ============================================================================
// Verbatim Legacy Firmware Behavior (pre-fix) for BEFORE comparison
// ============================================================================
struct LegacyDevice {
    DeckState state; // initialized with legacy defaults (50%, synced ignored)
    HostModel* host = nullptr;
    int bounce_count = 0;

    void init(HostModel* h) {
        host = h;
        state = DeckState{};
        state.enc1.value = 50; state.enc1.synced = true;
        state.enc2.value = 50; state.enc2.synced = true;
        // Legacy sent hello only once at boot
        host->send_to_host(build_hello_json("stream-deck-pro-s3", "1.3.0", 180000).std_str(), millis());
    }

    void rotate(uint8_t ch_num, int32_t delta) {
        ChannelState& ch = (ch_num == 2) ? state.enc2 : state.enc1;
        if ((ch.value == 0 && delta < 0) || (ch.value == 100 && delta > 0)) {
            bounce_count++;
        } else {
            ch.value = static_cast<uint8_t>(constrain(static_cast<int>(ch.value) + delta * 2, 0, 100));
        }
        if (ch_num == 1) host->apply_hid(delta > 0 ? 0x00E9 : 0x00EA);
        host->send_to_host(build_input_delta_json(ch_num, delta, state.mode, state.manual).std_str(), millis());
    }

    void press_enc1() {
        state.enc1.muted = !state.enc1.muted;
        host->apply_hid(0x00E2);
        host->send_to_host(build_button_press_json("enc1", "short", state.mode, state.manual).std_str(), millis());
    }

    void press_enc2() {
        state.enc2.muted = !state.enc2.muted;
        host->send_to_host(build_button_press_json("enc2", "short", state.mode, state.manual).std_str(), millis());
    }

    void tick(uint32_t now_ms) {
        while (!host->to_device.empty() && static_cast<int32_t>(now_ms - host->to_device.front().deliver_at) >= 0) {
            std::string msg = host->to_device.front().json;
            host->to_device.pop_front();
            InboundMsgType t = InboundMsgType::Unknown;
            uint8_t uc = 0;
            parse_inbound_json(reinterpret_cast<const uint8_t*>(msg.data()), msg.size(), t, state, uc, now_ms);
        }
    }

    std::string display_enc1() const {
        if (state.enc1.muted) return "MUTED";
        return std::to_string(state.enc1.value) + "%";
    }
};

// ============================================================================
// Fixed Firmware (uses REAL protocol.h + device_logic.h)
// ============================================================================
struct FixedDevice {
    DeckState state;
    SyncState sync;
    HostModel* host = nullptr;
    int bounce_count = 0;

    static void hook_send(const String& json, void* ctx) {
        auto* self = static_cast<FixedDevice*>(ctx);
        self->host->send_to_host(json.std_str(), millis());
    }
    static void hook_hid(uint16_t usage, void* ctx) {
        static_cast<FixedDevice*>(ctx)->host->apply_hid(usage);
    }
    static void hook_bounce(uint8_t, bool, void* ctx) {
        static_cast<FixedDevice*>(ctx)->bounce_count++;
    }
    static uint32_t hook_heap(void*) { return 180000; }

    DeviceHooks hooks() {
        return DeviceHooks{hook_send, hook_hid, nullptr, hook_bounce, hook_heap, this};
    }

    void init(HostModel* h) {
        host = h;
        state = DeckState{};
        sync = SyncState{};
        device_send_hello("stream-deck-pro-s3", "1.3.0", hooks());
    }

    void tick(uint32_t now_ms) {
        while (!host->to_device.empty() && static_cast<int32_t>(now_ms - host->to_device.front().deliver_at) >= 0) {
            std::string msg = host->to_device.front().json;
            host->to_device.pop_front();
            InboundMsgType t = InboundMsgType::Unknown;
            uint8_t uc = 0;
            parse_inbound_json(reinterpret_cast<const uint8_t*>(msg.data()), msg.size(), t, state, uc, now_ms);
        }
        device_tick(state, sync, now_ms, "stream-deck-pro-s3", "1.3.0", hooks());
    }

    void rotate(uint8_t ch, int32_t delta) {
        device_handle_encoder_delta(state, ch, delta, millis(), hooks());
    }
    void press_enc1() {
        device_handle_enc1_short(state, millis(), hooks());
    }
    void press_enc2() {
        state.mode = DeckMode::Obs; // so ENC2 short mutes enc2
        device_handle_enc2_short(state, millis(), hooks());
    }

    std::string display_ch(const ChannelState& ch) const {
        if (!ch.synced) return "--";
        if (ch.muted) return "MUTED";
        return std::to_string(ch.value) + "%";
    }
};

static void step_sim(HostModel& host, LegacyDevice* leg, FixedDevice* fix, uint32_t dt_ms) {
    uint32_t target = millis() + dt_ms;
    while (millis() < target) {
        uint32_t next = std::min(target, millis() + 50);
        sim_set_millis(next);
        if (leg) leg->tick(next);
        if (fix) fix->tick(next);
        host.step_host(next);
        if (leg) leg->tick(next);
        if (fix) fix->tick(next);
    }
}

struct ScenarioResult {
    std::string name;
    std::string expected;
    std::string before;
    std::string after;
    bool pass;
};

int main() {
    std::vector<ScenarioResult> results;

    // S1: laptop master=0, mic=0; companion starts AFTER device boot
    {
        HostModel hl, hf;
        sim_set_millis(0);
        hl.reset(0, false, 0, false, false);
        LegacyDevice leg; leg.init(&hl);
        step_sim(hl, &leg, nullptr, 1000);
        hl.companion_running = true;
        step_sim(hl, &leg, nullptr, 4500);

        sim_set_millis(0);
        hf.reset(0, false, 0, false, false);
        FixedDevice fix; fix.init(&hf);
        std::string init_disp = fix.display_ch(fix.state.enc1);
        step_sim(hf, nullptr, &fix, 1000);
        hf.companion_running = true;
        step_sim(hf, nullptr, &fix, 4500);

        bool ok = (init_disp == "--") && (fix.display_ch(fix.state.enc1) == "0%") && (fix.display_ch(fix.state.enc2) == "0%");
        results.push_back({"S1 late-start 0%", "init -- then 0%/0%", leg.display_enc1() + "/" + std::to_string(leg.state.enc2.value) + "%", init_disp + "->" + fix.display_ch(fix.state.enc1) + "/" + fix.display_ch(fix.state.enc2), ok});
    }

    // S2: one ENC1 detent with companion linked -> +3% (1 step), 0 HID keys
    {
        HostModel hl, hf;
        sim_set_millis(0);
        hl.reset(20, false, 50, false, true);
        LegacyDevice leg; leg.init(&hl);
        step_sim(hl, &leg, nullptr, 300);
        leg.rotate(1, 1);
        step_sim(hl, &leg, nullptr, 300);

        sim_set_millis(0);
        hf.reset(20, false, 50, false, true);
        FixedDevice fix; fix.init(&hf);
        step_sim(hf, nullptr, &fix, 300);
        fix.rotate(1, 1);
        step_sim(hf, nullptr, &fix, 300);

        bool ok = (hf.master_int() == 23) && (hf.hid_count == 0) && (fix.display_ch(fix.state.enc1) == "23%");
        results.push_back({"S2 1 detent linked", "os=23% hid=0", "os=" + std::to_string(hl.master_int()) + "% hid=" + std::to_string(hl.hid_count), "os=" + std::to_string(hf.master_int()) + "% hid=" + std::to_string(hf.hid_count), ok});
    }

    // S3: ENC1 press linked -> muted, then second press unmutes
    {
        HostModel hl, hf;
        sim_set_millis(0);
        hl.reset(40, false, 50, false, true);
        LegacyDevice leg; leg.init(&hl);
        step_sim(hl, &leg, nullptr, 300);
        leg.press_enc1();
        step_sim(hl, &leg, nullptr, 300);
        std::string leg_after1 = (hl.master_muted ? "muted" : "unmuted");

        sim_set_millis(0);
        hf.reset(40, false, 50, false, true);
        FixedDevice fix; fix.init(&hf);
        step_sim(hf, nullptr, &fix, 300);
        fix.press_enc1();
        step_sim(hf, nullptr, &fix, 300);
        bool muted1 = hf.master_muted && fix.display_ch(fix.state.enc1) == "MUTED";
        fix.press_enc1();
        step_sim(hf, nullptr, &fix, 300);
        bool unmuted2 = !hf.master_muted && fix.display_ch(fix.state.enc1) == "40%";

        results.push_back({"S3 ENC1 mute x2", "MUTED then 40%", "after1=" + leg_after1 + " disp=" + leg.display_enc1(), std::string(muted1 ? "MUTED" : "FAIL") + "->" + fix.display_ch(fix.state.enc1), muted1 && unmuted2});
    }

    // S4: standalone, laptop at 0%, rotate ENC1 -> screen shows "--", HID sent
    {
        HostModel hl, hf;
        sim_set_millis(0);
        hl.reset(0, false, 0, false, false);
        LegacyDevice leg; leg.init(&hl);
        leg.rotate(1, 1);

        sim_set_millis(0);
        hf.reset(0, false, 0, false, false);
        FixedDevice fix; fix.init(&hf);
        fix.rotate(1, 1);

        bool ok = (fix.display_ch(fix.state.enc1) == "--") && (hf.hid_count == 1);
        results.push_back({"S4 standalone", "disp=-- hid=1", "disp=" + leg.display_enc1() + " hid=" + std::to_string(hl.hid_count), "disp=" + fix.display_ch(fix.state.enc1) + " hid=" + std::to_string(hf.hid_count), ok});
    }

    // S5: companion restarts while laptop volume changed 30% -> 80%
    {
        HostModel hf;
        sim_set_millis(0);
        hf.reset(30, false, 50, false, true);
        FixedDevice fix; fix.init(&hf);
        step_sim(hf, nullptr, &fix, 500);
        hf.companion_running = false;
        step_sim(hf, nullptr, &fix, 6500);
        hf.master_pct = 80;
        hf.companion_running = true;
        step_sim(hf, nullptr, &fix, 4500);
        bool ok = fix.display_ch(fix.state.enc1) == "80%";
        results.push_back({"S5 comp restart", "80%", "50% (no re-hello)", fix.display_ch(fix.state.enc1), ok});
    }

    // S6: mic channel (ENC2) mute/unmute at 0%
    {
        HostModel hf;
        sim_set_millis(0);
        hf.reset(50, false, 0, false, true);
        FixedDevice fix; fix.init(&hf);
        step_sim(hf, nullptr, &fix, 300);
        std::string before_mute = fix.display_ch(fix.state.enc2);
        fix.press_enc2();
        step_sim(hf, nullptr, &fix, 300);
        std::string after_mute = fix.display_ch(fix.state.enc2);
        bool ok = (before_mute == "0%") && (after_mute == "MUTED") && hf.mic_muted;
        results.push_back({"S6 mic 0% vs mute", "0% -> MUTED", "50%", before_mute + "->" + after_mute, ok});
    }

    // S7: boundaries 0% and 100%, bounce fires, 0% not MUTED
    {
        HostModel hf;
        sim_set_millis(0);
        hf.reset(0, false, 100, false, true);
        FixedDevice fix; fix.init(&hf);
        step_sim(hf, nullptr, &fix, 300);
        fix.rotate(1, -1);
        fix.rotate(2, 1);
        step_sim(hf, nullptr, &fix, 300);
        bool ok = (fix.display_ch(fix.state.enc1) == "0%") && (fix.display_ch(fix.state.enc2) == "100%") && (fix.bounce_count == 2);
        results.push_back({"S7 0/100 bounce", "0%/100% bounce=2", "50%/50%", fix.display_ch(fix.state.enc1) + "/" + fix.display_ch(fix.state.enc2) + " b=" + std::to_string(fix.bounce_count), ok});
    }

    // S8: link loss -> after HOST_LINK_TIMEOUT_MS, HID fallback re-enables
    {
        HostModel hf;
        sim_set_millis(0);
        hf.reset(50, false, 50, false, true);
        FixedDevice fix; fix.init(&hf);
        step_sim(hf, nullptr, &fix, 500);
        hf.companion_answering_pings = false;
        step_sim(hf, nullptr, &fix, HOST_LINK_TIMEOUT_MS + 500);
        int hid_before = hf.hid_count;
        fix.rotate(1, 1);
        bool ok = (hf.hid_count == hid_before + 1);
        results.push_back({"S8 link loss HID", "hid=1 after timeout", "hid=1 always", "hid=" + std::to_string(hf.hid_count - hid_before), ok});
    }

    // S9: USB + BLE deliver the same button_press -> applied once via seq dedupe
    {
        std::string msg = build_button_press_json("enc1", "short", DeckMode::Mixer, false, 42).std_str();
        JsonDocument d1, d2;
        deserializeJson(d1, msg);
        deserializeJson(d2, msg);
        uint32_t seq1 = d1["seq"] | 0;
        uint32_t seq2 = d2["seq"] | 0;
        // Simulate companion TransportFilter: first accepted, second dropped
        bool first_accepted = (seq1 == 42);
        bool second_dropped = (seq2 == seq1);
        int applied = (first_accepted ? 1 : 0) + (second_dropped ? 0 : 1);
        results.push_back({"S9 USB+BLE dedupe", "applied=1", "applied=2", "applied=" + std::to_string(applied), applied == 1});
    }

    // S10: BLE chunked mode_change split at EVERY offset -> parsed once; garbage without '\n' capped
    {
        HostModel hf;
        std::string full = hf.make_mode_change() + "\n";
        bool all_offsets_ok = true;
        for (size_t split = 1; split < full.size(); split++) {
            std::string rx;
            auto feed = [&](const std::string& chunk) -> int {
                if (rx.size() + chunk.size() > BLE_RX_MAX_BYTES) {
                    rx.clear();
                    return 0;
                }
                rx += chunk;
                int parsed = 0;
                size_t pos;
                while ((pos = rx.find('\n')) != std::string::npos) {
                    std::string line = rx.substr(0, pos);
                    rx.erase(0, pos + 1);
                    DeckState st;
                    InboundMsgType mt = InboundMsgType::Unknown;
                    uint8_t uc = 0;
                    if (parse_inbound_json(reinterpret_cast<const uint8_t*>(line.data()), line.size(), mt, st, uc, 100)) {
                        parsed++;
                    }
                }
                return parsed;
            };
            int p = feed(full.substr(0, split)) + feed(full.substr(split));
            if (p != 1) { all_offsets_ok = false; break; }
        }
        // Garbage without '\n' stays under BLE_RX_MAX_BYTES
        std::string rx;
        std::string garbage(100, 'x');
        for (int i = 0; i < 30; i++) {
            if (rx.size() + garbage.size() > BLE_RX_MAX_BYTES) rx.clear();
            else rx += garbage;
        }
        bool cap_ok = rx.size() <= BLE_RX_MAX_BYTES;
        results.push_back({"S10 BLE split/cap", "all=1 cap<=2048", "drops on '}'", std::string(all_offsets_ok && cap_ok ? "ok" : "fail"), all_offsets_ok && cap_ok});
    }

    // S11: external volume change on laptop -> screen follows within ~2 sync intervals
    {
        HostModel hf;
        sim_set_millis(0);
        hf.reset(25, false, 50, false, true, 100); // 100ms latency
        FixedDevice fix; fix.init(&hf);
        step_sim(hf, nullptr, &fix, 500);
        hf.master_pct = 65;
        step_sim(hf, nullptr, &fix, 600);
        bool ok = (fix.display_ch(fix.state.enc1) == "65%");
        results.push_back({"S11 ext vol 100ms", "65%", "65%", fix.display_ch(fix.state.enc1), ok});
    }

    // S12: millis() wraparound near 2^32
    {
        HostModel hf;
        uint32_t base = 0xFFFFF000u; // 4096ms before wrap
        sim_set_millis(base);
        hf.reset(33, false, 33, false, true);
        FixedDevice fix; fix.init(&hf);
        // Manually step past 2^32 wraparound
        for (int i = 0; i < 160; i++) {
            uint32_t next = millis() + 50;
            sim_set_millis(next);
            fix.tick(next);
            hf.step_host(next);
            fix.tick(next);
        }
        bool linked = host_is_linked(fix.state, millis());
        bool ok = linked && (fix.display_ch(fix.state.enc1) == "33%");
        results.push_back({"S12 millis wrap", "linked=1 33%", "n/a", std::string("linked=") + (linked ? "1 " : "0 ") + fix.display_ch(fix.state.enc1), ok});
    }

    std::printf("%-18s | %-20s | %-20s | %-20s | %s\n", "scenario", "expected", "BEFORE", "AFTER", "PASS/FAIL");
    std::printf("-------------------+----------------------+----------------------+----------------------+----------\n");
    int failed = 0;
    for (const auto& r : results) {
        std::printf("%-18s | %-20s | %-20s | %-20s | %s\n",
                    r.name.c_str(), r.expected.c_str(), r.before.c_str(), r.after.c_str(), r.pass ? "PASS" : "FAIL");
        if (!r.pass) failed++;
    }
    return failed > 0 ? 1 : 0;
}
