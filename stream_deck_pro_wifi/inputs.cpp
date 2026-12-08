#include "inputs.h"
#include "pins.h"
#include <soc/soc_caps.h>
#include <esp_idf_version.h>

#if SOC_PCNT_SUPPORTED && (ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0))
  #define USE_IDF5_PCNT 1
  #include <driver/pulse_cnt.h>
#elif defined(SOC_PCNT_UNITS_PER_GROUP)
  #define USE_ESP32_ENCODER_LIB 1
  #include <ESP32Encoder.h>
#else
  #define USE_ISR_ENCODER 1
#endif

namespace {

#if defined(USE_IDF5_PCNT)
struct PcntEncoder {
    pcnt_unit_handle_t unit = nullptr;
    int32_t remainder = 0;

    void init(uint8_t clk, uint8_t dt) {
        pinMode(clk, INPUT_PULLUP);
        pinMode(dt, INPUT_PULLUP);

        pcnt_unit_config_t unit_cfg = {};
        unit_cfg.low_limit = -1000;
        unit_cfg.high_limit = 1000;
        ESP_ERROR_CHECK(pcnt_new_unit(&unit_cfg, &unit));

        pcnt_glitch_filter_config_t filter_cfg = {};
        filter_cfg.max_glitch_ns = 1000;
        ESP_ERROR_CHECK(pcnt_unit_set_glitch_filter(unit, &filter_cfg));

        pcnt_chan_config_t chan_cfg = {};
        chan_cfg.edge_gpio_num = clk;
        chan_cfg.level_gpio_num = dt;
        pcnt_channel_handle_t chan = nullptr;
        ESP_ERROR_CHECK(pcnt_new_channel(unit, &chan_cfg, &chan));

        // Half-quadrature: 2 counts per mechanical detent
        ESP_ERROR_CHECK(pcnt_channel_set_edge_action(
            chan, PCNT_CHANNEL_EDGE_ACTION_DECREASE, PCNT_CHANNEL_EDGE_ACTION_INCREASE));
        ESP_ERROR_CHECK(pcnt_channel_set_level_action(
            chan, PCNT_CHANNEL_LEVEL_ACTION_KEEP, PCNT_CHANNEL_LEVEL_ACTION_INVERSE));

        ESP_ERROR_CHECK(pcnt_unit_enable(unit));
        ESP_ERROR_CHECK(pcnt_unit_clear_count(unit));
        ESP_ERROR_CHECK(pcnt_unit_start(unit));
    }

    int32_t read_detents() {
        int raw = 0;
        pcnt_unit_get_count(unit, &raw);
        if (raw == 0) return 0;
        pcnt_unit_clear_count(unit);

        int32_t total = static_cast<int32_t>(raw) + remainder;
        int32_t detents = total / 2;
        remainder = total % 2;
        return detents;
    }
};

PcntEncoder enc1;
PcntEncoder enc2;

#elif defined(USE_ESP32_ENCODER_LIB)
ESP32Encoder enc1;
ESP32Encoder enc2;
int64_t enc1_rem = 0;
int64_t enc2_rem = 0;

int32_t read_encoder_detents(ESP32Encoder& enc, int64_t& remainder) {
    int64_t raw = enc.getCount();
    if (raw == 0) return 0;
    enc.clearCount();

    int64_t total = raw + remainder;
    int32_t detents = static_cast<int32_t>(total / 2);
    remainder = total % 2;
    return detents;
}

#else
struct IsrEncoder {
    uint8_t clk = 0;
    uint8_t dt = 0;
    volatile int32_t count = 0;
    uint8_t prev_clk = HIGH;
    int32_t remainder = 0;

    static void IRAM_ATTR isr(void* arg) {
        auto* self = static_cast<IsrEncoder*>(arg);
        uint8_t c = digitalRead(self->clk);
        if (c != self->prev_clk) {
            self->prev_clk = c;
            uint8_t d = digitalRead(self->dt);
            self->count += (c == d) ? -1 : 1;
        }
    }

    void init(uint8_t clk_pin, uint8_t dt_pin) {
        clk = clk_pin;
        dt = dt_pin;
        pinMode(clk, INPUT_PULLUP);
        pinMode(dt, INPUT_PULLUP);
        prev_clk = digitalRead(clk);
        attachInterruptArg(digitalPinToInterrupt(clk), isr, this, CHANGE);
    }

    int32_t read_detents() {
        noInterrupts();
        int32_t raw = count;
        count = 0;
        interrupts();
        if (raw == 0) return 0;

        int32_t total = raw + remainder;
        int32_t detents = total / 2;
        remainder = total % 2;
        return detents;
    }
};

IsrEncoder enc1;
IsrEncoder enc2;
#endif

InputTuning active_tuning;

struct DebouncedButton {
    uint8_t pin;
    bool last_raw;
    bool stable_state;
    uint32_t last_change_ms;
    uint32_t press_start_ms;
    uint32_t pending_short_at;
    bool pending_short;
    bool long_fired;
    bool chord_consumed;

    void init(uint8_t p) {
        pin = p;
        pinMode(pin, INPUT_PULLUP);
        bool r = (digitalRead(pin) == LOW);
        last_raw = r;
        stable_state = r;
        last_change_ms = millis();
        press_start_ms = 0;
        pending_short_at = 0;
        pending_short = false;
        long_fired = false;
        chord_consumed = false;
    }

    void poll(bool allow_long, bool& out_short, bool& out_long, bool& out_double) {
        out_short = false;
        out_long = false;
        out_double = false;

        uint32_t now = millis();
        bool raw = (digitalRead(pin) == LOW); // active-low

        if (raw != last_raw) {
            last_raw = raw;
            last_change_ms = now;
        }

        if ((now - last_change_ms) >= active_tuning.debounce_ms) {
            if (raw != stable_state) {
                stable_state = raw;
                if (stable_state) {
                    press_start_ms = now;
                    long_fired = false;
                    chord_consumed = false;
                } else {
                    if (!long_fired && !chord_consumed) {
                        if (pending_short && (now - pending_short_at) <= active_tuning.dbl_ms) {
                            pending_short = false;
                            out_double = true;
                        } else if (active_tuning.dbl_ms > 0) {
                            pending_short = true;
                            pending_short_at = now;
                        } else {
                            out_short = true;
                        }
                    } else {
                        pending_short = false;
                    }
                    chord_consumed = false;
                }
            }
        }

        if (pending_short && !stable_state && (now - pending_short_at) > active_tuning.dbl_ms) {
            pending_short = false;
            out_short = true;
        }

        if (allow_long && stable_state && !long_fired && !chord_consumed) {
            if ((now - press_start_ms) >= active_tuning.long_ms) {
                long_fired = true;
                pending_short = false;
                out_long = true;
            }
        }
    }
};

uint32_t enc1_last_ms = 0;
uint32_t enc2_last_ms = 0;
int32_t enc1_last_dir = 0;
int32_t enc2_last_dir = 0;

int32_t apply_enc_tuning(int32_t raw_delta, bool invert, uint32_t& last_ms, int32_t& last_dir) {
    if (raw_delta == 0) return 0;
    int32_t d = invert ? -raw_delta : raw_delta;
    int32_t dir = (d > 0) ? 1 : -1;
    uint32_t now = millis();
    int32_t mult = 1;
    if (active_tuning.enc_accel && dir == last_dir) {
        uint32_t dt = now - last_ms;
        if (dt <= 20) mult = 3;
        else if (dt <= 50) mult = 2;
    }
    last_ms = now;
    last_dir = dir;
    return d * mult;
}

DebouncedButton btn_enc1;
DebouncedButton btn_enc2;
DebouncedButton btn_sw1;
DebouncedButton btn_sw2;

} // namespace

void inputs_init() {
#if defined(USE_IDF5_PCNT)
    enc1.init(PIN_ENC1_CLK, PIN_ENC1_DT);
    enc2.init(PIN_ENC2_CLK, PIN_ENC2_DT);
#elif defined(USE_ESP32_ENCODER_LIB)
    ESP32Encoder::useInternalWeakPullResistors = puType::up;
    enc1.attachHalfQuad(PIN_ENC1_CLK, PIN_ENC1_DT);
    enc1.clearCount();
    enc2.attachHalfQuad(PIN_ENC2_CLK, PIN_ENC2_DT);
    enc2.clearCount();
#else
    enc1.init(PIN_ENC1_CLK, PIN_ENC1_DT);
    enc2.init(PIN_ENC2_CLK, PIN_ENC2_DT);
#endif

    btn_enc1.init(PIN_ENC1_SW);
    btn_enc2.init(PIN_ENC2_SW);
    btn_sw1.init(PIN_SW1);
    btn_sw2.init(PIN_SW2);
}

void inputs_set_tuning(const InputTuning& tuning) {
    active_tuning = tuning;
}

void inputs_poll(InputEvents& events) {
    events = InputEvents{};

#if defined(USE_IDF5_PCNT) || defined(USE_ISR_ENCODER)
    events.enc1_delta = apply_enc_tuning(enc1.read_detents(), active_tuning.enc1_invert, enc1_last_ms, enc1_last_dir);
    events.enc2_delta = apply_enc_tuning(enc2.read_detents(), active_tuning.enc2_invert, enc2_last_ms, enc2_last_dir);
#else
    events.enc1_delta = apply_enc_tuning(read_encoder_detents(enc1, enc1_rem), active_tuning.enc1_invert, enc1_last_ms, enc1_last_dir);
    events.enc2_delta = apply_enc_tuning(read_encoder_detents(enc2, enc2_rem), active_tuning.enc2_invert, enc2_last_ms, enc2_last_dir);
#endif

    btn_enc1.poll(true, events.enc1_short, events.enc1_long, events.enc1_double);
    btn_enc2.poll(true, events.enc2_short, events.enc2_long, events.enc2_double);

    btn_sw1.poll(true, events.sw1_short, events.sw1_long, events.sw1_double);
    btn_sw2.poll(true, events.sw2_short, events.sw2_long, events.sw2_double);

    if (btn_sw1.stable_state && btn_sw2.stable_state &&
        !btn_sw1.chord_consumed && !btn_sw2.chord_consumed) {
        uint32_t dt = (btn_sw1.press_start_ms >= btn_sw2.press_start_ms)
            ? (btn_sw1.press_start_ms - btn_sw2.press_start_ms)
            : (btn_sw2.press_start_ms - btn_sw1.press_start_ms);
        if (dt <= 80) {
            events.sw_both_pressed = true;
            btn_sw1.chord_consumed = true;
            btn_sw2.chord_consumed = true;
            btn_sw1.pending_short = false;
            btn_sw2.pending_short = false;
        }
    }
}
