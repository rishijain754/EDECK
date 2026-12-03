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

struct DebouncedButton {
    uint8_t pin;
    bool last_raw;
    bool stable_state;
    uint32_t last_change_ms;
    uint32_t press_start_ms;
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
        long_fired = false;
        chord_consumed = false;
    }

    void poll(bool allow_long, bool& out_short, bool& out_long) {
        out_short = false;
        out_long = false;

        uint32_t now = millis();
        bool raw = (digitalRead(pin) == LOW); // active-low

        if (raw != last_raw) {
            last_raw = raw;
            last_change_ms = now;
        }

        if ((now - last_change_ms) >= BTN_DEBOUNCE_MS) {
            if (raw != stable_state) {
                stable_state = raw;
                if (stable_state) {
                    press_start_ms = now;
                    long_fired = false;
                    chord_consumed = false;
                } else {
                    if (!long_fired && !chord_consumed) {
                        out_short = true;
                    }
                    chord_consumed = false;
                }
            }
        }

        if (allow_long && stable_state && !long_fired && !chord_consumed) {
            if ((now - press_start_ms) >= BTN_LONG_PRESS_MS) {
                long_fired = true;
                out_long = true;
            }
        }
    }
};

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

void inputs_poll(InputEvents& events) {
    events = InputEvents{};

#if defined(USE_IDF5_PCNT) || defined(USE_ISR_ENCODER)
    events.enc1_delta = enc1.read_detents();
    events.enc2_delta = enc2.read_detents();
#else
    events.enc1_delta = read_encoder_detents(enc1, enc1_rem);
    events.enc2_delta = read_encoder_detents(enc2, enc2_rem);
#endif

    btn_enc1.poll(true, events.enc1_short, events.enc1_long);
    btn_enc2.poll(true, events.enc2_short, events.enc2_long);

    btn_sw1.poll(true, events.sw1_short, events.sw1_long);
    btn_sw2.poll(true, events.sw2_short, events.sw2_long);

    if (btn_sw1.stable_state && btn_sw2.stable_state &&
        !btn_sw1.chord_consumed && !btn_sw2.chord_consumed) {
        uint32_t dt = (btn_sw1.press_start_ms >= btn_sw2.press_start_ms)
            ? (btn_sw1.press_start_ms - btn_sw2.press_start_ms)
            : (btn_sw2.press_start_ms - btn_sw1.press_start_ms);
        if (dt <= 80) {
            events.sw_both_pressed = true;
            btn_sw1.chord_consumed = true;
            btn_sw2.chord_consumed = true;
        }
    }
}
