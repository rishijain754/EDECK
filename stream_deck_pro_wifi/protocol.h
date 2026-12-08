#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

constexpr const char* FW_VERSION        = "1.3.0";
constexpr uint32_t HOST_LINK_TIMEOUT_MS = 6000; // no valid inbound message for this long => host not linked
constexpr uint32_t PING_INTERVAL_MS     = 2000; // firmware ping period
constexpr uint32_t SYNC_RETRY_MS        = 2000; // hello retry period while unsynced
constexpr uint8_t  SYNC_MAX_ATTEMPTS    = 5;    // then stop until the link state changes
constexpr uint32_t NVS_DEBOUNCE_MS      = 1500; // quiet period before persisting settings
constexpr size_t   BLE_RX_MAX_BYTES     = 2048;

enum class DeckMode : uint8_t {
    Mixer = 0,
    Spotify,
    Obs,
    System,
    Custom,
    COUNT
};

inline const char* mode_to_str(DeckMode mode) {
    switch (mode) {
        case DeckMode::Mixer:   return "mixer";
        case DeckMode::Spotify: return "spotify";
        case DeckMode::Obs:     return "obs";
        case DeckMode::System:  return "system";
        case DeckMode::Custom:  return "custom";
        default:                return "mixer";
    }
}

inline DeckMode str_to_mode(const char* s) {
    if (!s) return DeckMode::Mixer;
    if (strcmp(s, "spotify") == 0) return DeckMode::Spotify;
    if (strcmp(s, "obs") == 0)     return DeckMode::Obs;
    if (strcmp(s, "system") == 0)  return DeckMode::System;
    if (strcmp(s, "custom") == 0)  return DeckMode::Custom;
    return DeckMode::Mixer; // handles "mixer" and "default"
}

inline DeckMode cycle_mode(DeckMode current, int direction) {
    int count = static_cast<int>(DeckMode::COUNT);
    int idx = (static_cast<int>(current) + direction) % count;
    if (idx < 0) idx += count;
    return static_cast<DeckMode>(idx);
}

struct ChannelState {
    char id[32]    = "";
    char label[32] = "Master";
    uint8_t value  = 0;
    bool muted     = false;
    bool synced    = false;
    char icon[24]  = "speaker";
};

struct SlotConfig {
    char label[32]      = "";
    uint8_t bitmap[128] = {0};
    bool has_bitmap     = false;
};

enum class OledLayout : uint8_t {
    IconLabel = 0,
    BigValue,
    HSlider,
    VBar,
    List,
    Grid2
};

enum class OledTheme : uint8_t {
    Minimal = 0,
    Bold,
    Retro,
    Compact
};

inline OledLayout str_to_layout(const char* s) {
    if (!s) return OledLayout::IconLabel;
    if (strcmp(s, "big_value") == 0) return OledLayout::BigValue;
    if (strcmp(s, "h_slider") == 0)  return OledLayout::HSlider;
    if (strcmp(s, "v_bar") == 0)     return OledLayout::VBar;
    if (strcmp(s, "list") == 0)      return OledLayout::List;
    if (strcmp(s, "grid_2") == 0)    return OledLayout::Grid2;
    return OledLayout::IconLabel;
}

inline OledTheme str_to_theme(const char* s) {
    if (!s) return OledTheme::Minimal;
    if (strcmp(s, "bold") == 0)    return OledTheme::Bold;
    if (strcmp(s, "retro") == 0)   return OledTheme::Retro;
    if (strcmp(s, "compact") == 0) return OledTheme::Compact;
    return OledTheme::Minimal;
}

struct DisplayConfig {
    OledTheme theme      = OledTheme::Minimal;
    OledLayout layout1   = OledLayout::IconLabel;
    OledLayout layout2   = OledLayout::IconLabel;
    bool invert1         = false;
    bool invert2         = false;
    uint16_t overlay_ms  = 1500;
    uint16_t dim_sec     = 45;
    uint16_t off_sec     = 180;
    bool pixel_shift     = true;
};

struct InputTuning {
    uint16_t debounce_ms = 20;
    uint16_t long_ms     = 600;
    uint16_t dbl_ms      = 300;
    uint8_t enc1_step    = 2;
    uint8_t enc2_step    = 2;
    bool enc1_invert     = false;
    bool enc2_invert     = false;
    bool enc_accel       = true;
};

struct DeckState {
    DeckMode mode        = DeckMode::Mixer;
    bool manual          = false;
    ChannelState enc1    = {"master", "Master", 0, false, false, "speaker"};
    ChannelState enc2    = {"mic", "Mic", 0, false, false, "mic"};
    SlotConfig slots[static_cast<size_t>(DeckMode::COUNT)][2];
    DisplayConfig disp_cfg;
    InputTuning input_cfg;
    int mixer_index      = 0;
    int mixer_count      = 0;
    bool ble_connected   = false;
    bool usb_connected   = false;
    bool wifi_connected  = false;
    bool host_seen       = false;
    uint32_t host_last_rx_ms = 0;
    uint32_t ble_last_rx_ms  = 0;
    uint32_t usb_last_rx_ms  = 0;
    bool ble_host_seen   = false;
    bool usb_host_seen   = false;
    char pc_host[64]     = "";
};

enum class InboundMsgType : uint8_t {
    Unknown = 0,
    ModeChange,
    VolUpdate,
    MixerList,
    SlotConfig,
    DisplayCfg,
    InputCfg,
    Pong
};

// ============================================================================
// Outbound JSON Builders (ESP32 -> PC)
// ============================================================================

inline uint32_t next_outbound_seq() {
    static uint32_t seq = 0;
    return ++seq;
}

inline String build_hello_json(const char* device, const char* fw, uint32_t free_heap = 0, uint32_t seq = next_outbound_seq()) {
    JsonDocument doc;
    doc["type"] = "hello";
    doc["device"] = device;
    doc["fw"] = fw;
    doc["proto"] = 2;
    doc["seq"] = seq;
    if (free_heap > 0) {
        doc["free_heap"] = free_heap;
    }
    String out;
    serializeJson(doc, out);
    return out;
}

inline String build_input_delta_json(uint8_t channel, int delta, DeckMode mode, bool manual, uint32_t seq = next_outbound_seq()) {
    JsonDocument doc;
    doc["type"] = "input_delta";
    doc["channel"] = channel;
    doc["delta"] = delta;
    doc["mode"] = mode_to_str(mode);
    doc["manual"] = manual;
    doc["seq"] = seq;
    String out;
    serializeJson(doc, out);
    return out;
}

inline String build_button_press_json(const char* target, const char* press, DeckMode mode, bool manual, uint32_t seq = next_outbound_seq()) {
    JsonDocument doc;
    doc["type"] = "button_press";
    doc["target"] = target;
    doc["press"] = press;
    doc["mode"] = mode_to_str(mode);
    doc["manual"] = manual;
    doc["seq"] = seq;
    String out;
    serializeJson(doc, out);
    return out;
}

inline String build_mode_override_json(bool manual, DeckMode mode, uint32_t seq = next_outbound_seq()) {
    JsonDocument doc;
    doc["type"] = "mode_override";
    doc["manual"] = manual;
    doc["mode"] = mode_to_str(mode);
    doc["seq"] = seq;
    String out;
    serializeJson(doc, out);
    return out;
}

inline String build_select_mixer_json(const char* direction, uint32_t seq = next_outbound_seq()) {
    JsonDocument doc;
    doc["type"] = "select_mixer";
    doc["direction"] = direction;
    doc["seq"] = seq;
    String out;
    serializeJson(doc, out);
    return out;
}

inline String build_ping_json(uint32_t seq = next_outbound_seq()) {
    JsonDocument doc;
    doc["type"] = "ping";
    doc["seq"] = seq;
    String out;
    serializeJson(doc, out);
    return out;
}

// ============================================================================
// Inbound JSON Parser (PC -> ESP32)
// ============================================================================

inline int b64_val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

inline size_t decode_base64(const char* src, uint8_t* dst, size_t max_dst) {
    if (!src || !dst || max_dst == 0) return 0;
    size_t out_len = 0;
    uint32_t accum = 0;
    int bits = 0;
    for (size_t i = 0; src[i] != '\0'; i++) {
        char c = src[i];
        if (c == '=') break;
        if (c == ' ' || c == '\r' || c == '\n' || c == '\t') continue;
        int v = b64_val(c);
        if (v < 0) return 0;
        accum = (accum << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (out_len >= max_dst) return 0; // reject oversized payload
            dst[out_len++] = static_cast<uint8_t>((accum >> bits) & 0xFF);
        }
    }
    return out_len;
}

inline void copy_str(char* dst, size_t dst_len, const char* src, const char* fallback) {
    const char* val = (src && src[0] != '\0') ? src : fallback;
    strncpy(dst, val, dst_len - 1);
    dst[dst_len - 1] = '\0';
}

inline void parse_channel_obj(JsonObjectConst obj, ChannelState& ch) {
    if (obj.isNull()) return;
    if (obj["id"].is<const char*>()) {
        copy_str(ch.id, sizeof(ch.id), obj["id"], ch.id);
    }
    if (obj["label"].is<const char*>()) {
        copy_str(ch.label, sizeof(ch.label), obj["label"], ch.label);
    }
    if (obj["value"].is<int>()) {
        int v = obj["value"].as<int>();
        ch.value = static_cast<uint8_t>(constrain(v, 0, 100));
        ch.synced = true;
    }
    if (obj["muted"].is<bool>()) {
        ch.muted = obj["muted"].as<bool>();
    }
    if (obj["icon"].is<const char*>()) {
        copy_str(ch.icon, sizeof(ch.icon), obj["icon"], ch.icon);
    }
}

inline bool parse_inbound_json(const uint8_t* payload, size_t len, InboundMsgType& out_type, DeckState& state, uint8_t& updated_channel, uint32_t now_ms = millis()) {
    out_type = InboundMsgType::Unknown;
    updated_channel = 0;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, payload, len);
    if (err) {
        return false;
    }

    auto mark_rx = [&]() {
        state.host_seen = true;
        state.host_last_rx_ms = now_ms;
    };

    const char* type = doc["type"] | "";
    if (strcmp(type, "mode_change") == 0) {
        out_type = InboundMsgType::ModeChange;
        if (doc["mode"].is<const char*>()) {
            state.mode = str_to_mode(doc["mode"]);
        }
        if (doc["manual"].is<bool>()) {
            state.manual = doc["manual"].as<bool>();
        }
        if (doc["mixer_index"].is<int>()) {
            state.mixer_index = doc["mixer_index"].as<int>();
        }
        if (doc["mixer_count"].is<int>()) {
            state.mixer_count = doc["mixer_count"].as<int>();
        }
        parse_channel_obj(doc["enc1"].as<JsonObjectConst>(), state.enc1);
        parse_channel_obj(doc["enc2"].as<JsonObjectConst>(), state.enc2);
        updated_channel = 3; // both
        mark_rx();
        return true;
    }

    if (strcmp(type, "vol_update") == 0) {
        out_type = InboundMsgType::VolUpdate;
        int ch = doc["channel"] | 1;
        ChannelState* target = (ch == 2) ? &state.enc2 : &state.enc1;
        updated_channel = (ch == 2) ? 2 : 1;

        if (doc["value"].is<int>()) {
            target->value = static_cast<uint8_t>(constrain(doc["value"].as<int>(), 0, 100));
            target->synced = true;
        }
        if (doc["muted"].is<bool>()) {
            target->muted = doc["muted"].as<bool>();
        }
        if (doc["app"].is<const char*>()) {
            copy_str(target->label, sizeof(target->label), doc["app"], target->label);
        }
        if (doc["icon"].is<const char*>()) {
            copy_str(target->icon, sizeof(target->icon), doc["icon"], target->icon);
        }
        mark_rx();
        return true;
    }

    if (strcmp(type, "mixer_list") == 0) {
        out_type = InboundMsgType::MixerList;
        JsonArrayConst mixers = doc["mixers"].as<JsonArrayConst>();
        if (!mixers.isNull()) {
            state.mixer_count = static_cast<int>(mixers.size());
            int active = doc["active_index"] | 0;
            state.mixer_index = active;
            if (active >= 0 && active < state.mixer_count) {
                JsonObjectConst m = mixers[active].as<JsonObjectConst>();
                if (!m.isNull()) {
                    if (m["id"].is<const char*>()) {
                        copy_str(state.enc2.id, sizeof(state.enc2.id), m["id"], state.enc2.id);
                    }
                    if (m["name"].is<const char*>()) {
                        copy_str(state.enc2.label, sizeof(state.enc2.label), m["name"], state.enc2.label);
                    }
                    if (m["value"].is<int>()) {
                        state.enc2.value = static_cast<uint8_t>(constrain(m["value"].as<int>(), 0, 100));
                        state.enc2.synced = true;
                    }
                    if (m["muted"].is<bool>()) {
                        state.enc2.muted = m["muted"].as<bool>();
                    }
                    if (m["icon"].is<const char*>()) {
                        copy_str(state.enc2.icon, sizeof(state.enc2.icon), m["icon"], state.enc2.icon);
                    }
                    updated_channel = 2;
                }
            }
        }
        mark_rx();
        return true;
    }

    if (strcmp(type, "display_cfg") == 0) {
        out_type = InboundMsgType::DisplayCfg;
        if (doc["theme"].is<const char*>()) {
            state.disp_cfg.theme = str_to_theme(doc["theme"]);
        }
        if (doc["layout1"].is<const char*>()) {
            state.disp_cfg.layout1 = str_to_layout(doc["layout1"]);
        }
        if (doc["layout2"].is<const char*>()) {
            state.disp_cfg.layout2 = str_to_layout(doc["layout2"]);
        }
        if (doc["invert1"].is<bool>()) state.disp_cfg.invert1 = doc["invert1"].as<bool>();
        if (doc["invert2"].is<bool>()) state.disp_cfg.invert2 = doc["invert2"].as<bool>();
        if (doc["overlay_ms"].is<int>()) {
            state.disp_cfg.overlay_ms = static_cast<uint16_t>(constrain(doc["overlay_ms"].as<int>(), 500, 5000));
        }
        if (doc["dim_sec"].is<int>()) {
            state.disp_cfg.dim_sec = static_cast<uint16_t>(constrain(doc["dim_sec"].as<int>(), 0, 3600));
        }
        if (doc["off_sec"].is<int>()) {
            state.disp_cfg.off_sec = static_cast<uint16_t>(constrain(doc["off_sec"].as<int>(), 0, 7200));
        }
        if (doc["pixel_shift"].is<bool>()) state.disp_cfg.pixel_shift = doc["pixel_shift"].as<bool>();
        updated_channel = 3;
        mark_rx();
        return true;
    }

    if (strcmp(type, "input_cfg") == 0) {
        out_type = InboundMsgType::InputCfg;
        if (doc["debounce_ms"].is<int>()) {
            state.input_cfg.debounce_ms = static_cast<uint16_t>(constrain(doc["debounce_ms"].as<int>(), 5, 100));
        }
        if (doc["long_ms"].is<int>()) {
            state.input_cfg.long_ms = static_cast<uint16_t>(constrain(doc["long_ms"].as<int>(), 250, 3000));
        }
        if (doc["dbl_ms"].is<int>()) {
            state.input_cfg.dbl_ms = static_cast<uint16_t>(constrain(doc["dbl_ms"].as<int>(), 120, 800));
        }
        if (doc["enc1_step"].is<int>()) {
            state.input_cfg.enc1_step = static_cast<uint8_t>(constrain(doc["enc1_step"].as<int>(), 1, 20));
        }
        if (doc["enc2_step"].is<int>()) {
            state.input_cfg.enc2_step = static_cast<uint8_t>(constrain(doc["enc2_step"].as<int>(), 1, 20));
        }
        if (doc["enc1_invert"].is<bool>()) state.input_cfg.enc1_invert = doc["enc1_invert"].as<bool>();
        if (doc["enc2_invert"].is<bool>()) state.input_cfg.enc2_invert = doc["enc2_invert"].as<bool>();
        if (doc["enc_accel"].is<bool>()) state.input_cfg.enc_accel = doc["enc_accel"].as<bool>();
        mark_rx();
        return true;
    }

    if (strcmp(type, "slot_config") == 0) {
        out_type = InboundMsgType::SlotConfig;
        DeckMode target_mode = str_to_mode(doc["mode"] | "default");
        int slot_num = doc["slot"] | 1;
        if (slot_num < 1 || slot_num > 2) return false;

        SlotConfig& sc = state.slots[static_cast<size_t>(target_mode)][slot_num - 1];
        if (doc["label"].is<const char*>()) {
            copy_str(sc.label, sizeof(sc.label), doc["label"], "");
        }
        const char* b64 = doc["bitmap"] | "";
        if (b64[0] != '\0') {
            uint8_t tmp[128];
            size_t decoded = decode_base64(b64, tmp, sizeof(tmp));
            if (decoded == sizeof(sc.bitmap)) {
                memcpy(sc.bitmap, tmp, sizeof(sc.bitmap));
                sc.has_bitmap = true;
            } else {
                memset(sc.bitmap, 0, sizeof(sc.bitmap));
                sc.has_bitmap = false;
            }
        } else {
            memset(sc.bitmap, 0, sizeof(sc.bitmap));
            sc.has_bitmap = false;
        }
        updated_channel = static_cast<uint8_t>(slot_num);
        mark_rx();
        return true;
    }

    if (strcmp(type, "pong") == 0) {
        out_type = InboundMsgType::Pong;
        mark_rx();
        return true;
    }

    return false;
}
