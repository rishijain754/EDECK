#pragma once

#include <Arduino.h>
#include "protocol.h"

struct InputEvents {
    int32_t enc1_delta = 0;
    int32_t enc2_delta = 0;

    bool enc1_short  = false;
    bool enc1_long   = false;
    bool enc1_double = false;
    bool enc2_short  = false;
    bool enc2_long   = false;
    bool enc2_double = false;

    bool sw1_short  = false;
    bool sw1_long   = false;
    bool sw1_double = false;
    bool sw2_short  = false;
    bool sw2_long   = false;
    bool sw2_double = false;

    bool sw_both_pressed = false;
};

void inputs_init();
void inputs_set_tuning(const InputTuning& tuning);
void inputs_poll(InputEvents& events);
