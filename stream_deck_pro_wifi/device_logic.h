#pragma once

#include "protocol.h"

enum class InboundSource : uint8_t {
    Ble = 0,
    Usb = 1,
};

struct NvsDirtyState {
    bool disp  = false;
    bool input = false;
    bool slots = false;
    bool mode  = false;
    uint32_t last_dirty_ms = 0;

    bool any() const { return disp || input || slots || mode; }
};

struct DeviceHooks {
    void (*send)(const String& json, void* ctx) = nullptr;
    void (*hid_consumer)(uint16_t usage, void* ctx) = nullptr;
    void (*show_overlay)(uint8_t channel, const DeckState& state, void* ctx) = nullptr;
    void (*trigger_bounce)(uint8_t channel, bool at_max, void* ctx) = nullptr;
    void (*update_ui)(const DeckState& state, void* ctx) = nullptr;
    void (*set_input_tuning)(const InputTuning& tuning, void* ctx) = nullptr;
    void (*nvs_save)(const DeckState& state, bool disp, bool input, bool slots, bool mode, void* ctx) = nullptr;
    uint32_t (*free_heap)(void* ctx) = nullptr;
    void* ctx = nullptr;
};

struct SyncState {
    bool was_linked = false;
    uint8_t hello_attempts = 0;
    uint32_t last_hello_ms = 0;
    uint32_t last_ping_ms = 0;
    bool ping_initialized = false;
};

inline bool host_is_linked(const DeckState& state, uint32_t now_ms) {
    return state.host_seen &&
           (static_cast<uint32_t>(now_ms - state.host_last_rx_ms) < HOST_LINK_TIMEOUT_MS);
}

inline bool ble_host_is_linked(const DeckState& state, uint32_t now_ms) {
    return state.ble_connected && state.ble_host_seen &&
           (static_cast<uint32_t>(now_ms - state.ble_last_rx_ms) < HOST_LINK_TIMEOUT_MS);
}

inline bool usb_host_is_linked(const DeckState& state, uint32_t now_ms) {
    return state.usb_host_seen &&
           (static_cast<uint32_t>(now_ms - state.usb_last_rx_ms) < HOST_LINK_TIMEOUT_MS);
}

inline void nvs_mark_dirty(NvsDirtyState& dirty, InboundMsgType msg_type, uint32_t now_ms) {
    if (msg_type == InboundMsgType::DisplayCfg) dirty.disp = true;
    else if (msg_type == InboundMsgType::InputCfg) dirty.input = true;
    else if (msg_type == InboundMsgType::SlotConfig) dirty.slots = true;
    else if (msg_type == InboundMsgType::ModeChange) dirty.mode = true;
    else return;
    dirty.last_dirty_ms = now_ms;
}

inline void nvs_flush_if_due(const DeckState& state, NvsDirtyState& dirty, uint32_t now_ms, const DeviceHooks& hooks) {
    if (!dirty.any()) return;
    if (static_cast<uint32_t>(now_ms - dirty.last_dirty_ms) < NVS_DEBOUNCE_MS) return;
    if (hooks.nvs_save) {
        hooks.nvs_save(state, dirty.disp, dirty.input, dirty.slots, dirty.mode, hooks.ctx);
    }
    dirty.disp = false;
    dirty.input = false;
    dirty.slots = false;
    dirty.mode = false;
}

inline bool handle_inbound(
    DeckState& state,
    NvsDirtyState& dirty,
    const uint8_t* payload,
    size_t len,
    InboundSource source,
    uint32_t now_ms,
    const DeviceHooks& hooks
) {
    InboundMsgType msg_type = InboundMsgType::Unknown;
    uint8_t updated_ch = 0;
    if (!parse_inbound_json(payload, len, msg_type, state, updated_ch, now_ms)) {
        return false;
    }

    bool prev_usb = state.usb_connected;
    bool prev_ble = state.ble_connected;
    if (source == InboundSource::Usb) {
        state.usb_host_seen = true;
        state.usb_last_rx_ms = now_ms;
        state.usb_connected = true;
    } else {
        state.ble_host_seen = true;
        state.ble_last_rx_ms = now_ms;
        state.ble_connected = true;
    }

    nvs_mark_dirty(dirty, msg_type, now_ms);

    bool conn_changed = (prev_usb != state.usb_connected) || (prev_ble != state.ble_connected);
    if (msg_type == InboundMsgType::InputCfg) {
        if (hooks.set_input_tuning) hooks.set_input_tuning(state.input_cfg, hooks.ctx);
        if (conn_changed && hooks.update_ui) hooks.update_ui(state, hooks.ctx);
    } else if (msg_type != InboundMsgType::Pong || conn_changed) {
        if (hooks.update_ui) hooks.update_ui(state, hooks.ctx);
    }
    return true;
}

inline void device_sync_connection_flags(
    DeckState& state,
    bool hw_ble_connected,
    uint32_t now_ms,
    const DeviceHooks& hooks
) {
    bool new_usb = usb_host_is_linked(state, now_ms);
    if (state.ble_connected != hw_ble_connected || state.usb_connected != new_usb) {
        state.ble_connected = hw_ble_connected;
        state.usb_connected = new_usb;
        if (hooks.update_ui) hooks.update_ui(state, hooks.ctx);
    }
}

inline void device_send_hello(const char* device_name, const char* fw_version, const DeviceHooks& hooks) {
    if (!hooks.send) return;
    uint32_t heap = hooks.free_heap ? hooks.free_heap(hooks.ctx) : 0;
    hooks.send(build_hello_json(device_name, fw_version, heap), hooks.ctx);
}

inline void device_tick(
    DeckState& state,
    SyncState& sync,
    uint32_t now_ms,
    const char* device_name,
    const char* fw_version,
    const DeviceHooks& hooks
) {
    bool linked = host_is_linked(state, now_ms);

    if (!linked && sync.was_linked) {
        state.enc1.synced = false;
        state.enc2.synced = false;
    }

    if (linked && !sync.was_linked) {
        if (!state.enc1.synced || !state.enc2.synced) {
            sync.hello_attempts = 0;
            device_send_hello(device_name, fw_version, hooks);
            sync.hello_attempts = 1;
            sync.last_hello_ms = now_ms;
        }
    } else if (linked && (!state.enc1.synced || !state.enc2.synced)) {
        if (sync.hello_attempts < SYNC_MAX_ATTEMPTS &&
            static_cast<uint32_t>(now_ms - sync.last_hello_ms) >= SYNC_RETRY_MS) {
            device_send_hello(device_name, fw_version, hooks);
            sync.hello_attempts++;
            sync.last_hello_ms = now_ms;
        }
    }
    sync.was_linked = linked;

    if (!sync.ping_initialized ||
        static_cast<uint32_t>(now_ms - sync.last_ping_ms) >= PING_INTERVAL_MS) {
        sync.ping_initialized = true;
        sync.last_ping_ms = now_ms;
        if (hooks.send) {
            hooks.send(build_ping_json(), hooks.ctx);
        }
    }
}

inline void device_handle_encoder_delta(
    DeckState& state,
    uint8_t channel,
    int32_t delta,
    uint32_t now_ms,
    const DeviceHooks& hooks
) {
    if (delta == 0) return;

    ChannelState& ch = (channel == 2) ? state.enc2 : state.enc1;
    bool linked = host_is_linked(state, now_ms);

    if (ch.synced) {
        if ((ch.value == 0 && delta < 0) || (ch.value == 100 && delta > 0)) {
            if (hooks.show_overlay) hooks.show_overlay(channel, state, hooks.ctx);
            if (hooks.trigger_bounce) hooks.trigger_bounce(channel, delta > 0, hooks.ctx);
        } else {
            int step = (channel == 2) ? state.input_cfg.enc2_step : state.input_cfg.enc1_step;
            int next_val = constrain(static_cast<int>(ch.value) + delta * step, 0, 100);
            ch.value = static_cast<uint8_t>(next_val);
            if (hooks.show_overlay) hooks.show_overlay(channel, state, hooks.ctx);
        }
    } else {
        if (hooks.show_overlay) hooks.show_overlay(channel, state, hooks.ctx);
    }

    // Native BLE HID fallback ONLY when companion host is not linked
    if (!linked && hooks.hid_consumer) {
        if (state.mode == DeckMode::System && channel == 1) {
            hooks.hid_consumer(delta > 0 ? 0x006F : 0x0070, hooks.ctx); // Brightness Up / Down
        } else if (channel == 1 || state.mode == DeckMode::System) {
            hooks.hid_consumer(delta > 0 ? 0x00E9 : 0x00EA, hooks.ctx); // Volume Up / Down
        }
    }

    if (hooks.send) {
        hooks.send(build_input_delta_json(channel, delta, state.mode, state.manual), hooks.ctx);
    }
}

inline void device_handle_enc1_short(
    DeckState& state,
    uint32_t now_ms,
    const DeviceHooks& hooks
) {
    bool linked = host_is_linked(state, now_ms);
    if (state.enc1.synced) {
        state.enc1.muted = !state.enc1.muted;
    }
    if (hooks.show_overlay) hooks.show_overlay(1, state, hooks.ctx);
    if (!linked && hooks.hid_consumer) {
        hooks.hid_consumer(0x00E2, hooks.ctx); // HID Mute
    }
    if (hooks.send) {
        hooks.send(build_button_press_json("enc1", "short", state.mode, state.manual), hooks.ctx);
    }
}

inline void device_handle_enc2_short(
    DeckState& state,
    uint32_t now_ms,
    const DeviceHooks& hooks
) {
    (void)now_ms;
    if (state.mode == DeckMode::Mixer) {
        if (hooks.show_overlay) hooks.show_overlay(2, state, hooks.ctx);
        if (hooks.send) {
            hooks.send(build_select_mixer_json("next"), hooks.ctx);
        }
    } else {
        if (state.enc2.synced) {
            state.enc2.muted = !state.enc2.muted;
        }
        if (hooks.show_overlay) hooks.show_overlay(2, state, hooks.ctx);
        if (hooks.send) {
            hooks.send(build_button_press_json("enc2", "short", state.mode, state.manual), hooks.ctx);
        }
    }
}
