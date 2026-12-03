#pragma once

#include <Arduino.h>
#include <ArduinoJson.h>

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
    uint8_t value  = 50;
    bool muted     = false;
    char icon[24]  = "speaker";
};

struct SlotConfig {
    char label[32]      = "";
    uint8_t bitmap[128] = {0};
    bool has_bitmap     = false;
};

struct DeckState {
    DeckMode mode        = DeckMode::Mixer;
    bool manual          = false;
    ChannelState enc1    = {"master", "Master", 50, false, "speaker"};
    ChannelState enc2    = {"mic", "Mic", 50, false, "mic"};
    SlotConfig slots[static_cast<size_t>(DeckMode::COUNT)][2];
    int mixer_index      = 0;
    int mixer_count      = 0;
    bool ws_connected    = false;
    bool wifi_connected  = false;
    char pc_host[64]     = "";
};

enum class InboundMsgType : uint8_t {
    Unknown = 0,
    ModeChange,
    VolUpdate,
    MixerList,
    SlotConfig,
    Pong
};

// ============================================================================
// Outbound JSON Builders (ESP32 -> PC)
// ============================================================================

inline String build_hello_json(const char* device, const char* fw) {
    JsonDocument doc;
    doc["type"] = "hello";
    doc["device"] = device;
    doc["fw"] = fw;
    String out;
    serializeJson(doc, out);
    return out;
}

inline String build_input_delta_json(uint8_t channel, int delta, DeckMode mode, bool manual) {
    JsonDocument doc;
    doc["type"] = "input_delta";
    doc["channel"] = channel;
    doc["delta"] = delta;
    doc["mode"] = mode_to_str(mode);
    doc["manual"] = manual;
    String out;
    serializeJson(doc, out);
    return out;
}

inline String build_button_press_json(const char* target, const char* press, DeckMode mode, bool manual) {
    JsonDocument doc;
    doc["type"] = "button_press";
    doc["target"] = target;
    doc["press"] = press;
    doc["mode"] = mode_to_str(mode);
    doc["manual"] = manual;
    String out;
    serializeJson(doc, out);
    return out;
}

inline String build_mode_override_json(bool manual, DeckMode mode) {
    JsonDocument doc;
    doc["type"] = "mode_override";
    doc["manual"] = manual;
    doc["mode"] = mode_to_str(mode);
    String out;
    serializeJson(doc, out);
    return out;
}

inline String build_select_mixer_json(const char* direction) {
    JsonDocument doc;
    doc["type"] = "select_mixer";
    doc["direction"] = direction;
    String out;
    serializeJson(doc, out);
    return out;
}

inline String build_launch_app_json(const char* app) {
    JsonDocument doc;
    doc["type"] = "launch_app";
    doc["app"] = app;
    String out;
    serializeJson(doc, out);
    return out;
}

inline String build_ping_json() {
    JsonDocument doc;
    doc["type"] = "ping";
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
    }
    if (obj["muted"].is<bool>()) {
        ch.muted = obj["muted"].as<bool>();
    }
    if (obj["icon"].is<const char*>()) {
        copy_str(ch.icon, sizeof(ch.icon), obj["icon"], ch.icon);
    }
}

inline bool parse_inbound_json(const uint8_t* payload, size_t len, InboundMsgType& out_type, DeckState& state, uint8_t& updated_channel) {
    out_type = InboundMsgType::Unknown;
    updated_channel = 0;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, payload, len);
    if (err) {
        return false;
    }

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
        return true;
    }

    if (strcmp(type, "vol_update") == 0) {
        out_type = InboundMsgType::VolUpdate;
        int ch = doc["channel"] | 1;
        ChannelState* target = (ch == 2) ? &state.enc2 : &state.enc1;
        updated_channel = (ch == 2) ? 2 : 1;

        if (doc["value"].is<int>()) {
            target->value = static_cast<uint8_t>(constrain(doc["value"].as<int>(), 0, 100));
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
                        copy_str(state.enc1.id, sizeof(state.enc1.id), m["id"], state.enc1.id);
                    }
                    if (m["name"].is<const char*>()) {
                        copy_str(state.enc1.label, sizeof(state.enc1.label), m["name"], state.enc1.label);
                    }
                    if (m["value"].is<int>()) {
                        state.enc1.value = static_cast<uint8_t>(constrain(m["value"].as<int>(), 0, 100));
                    }
                    if (m["muted"].is<bool>()) {
                        state.enc1.muted = m["muted"].as<bool>();
                    }
                    if (m["icon"].is<const char*>()) {
                        copy_str(state.enc1.icon, sizeof(state.enc1.icon), m["icon"], state.enc1.icon);
                    }
                    updated_channel = 1;
                }
            }
        }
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
        return true;
    }

    if (strcmp(type, "pong") == 0) {
        out_type = InboundMsgType::Pong;
        return true;
    }

    return false;
}
