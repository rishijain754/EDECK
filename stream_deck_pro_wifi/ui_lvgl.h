#pragma once

#include <Arduino.h>
#include "protocol.h"

void ui_init();
void ui_loop();
void ui_wake();
void ui_update_state(const DeckState& state);
void ui_show_volume_overlay(uint8_t channel, const DeckState& state);
void ui_show_mode_select(bool active, uint8_t highlighted_idx);
void ui_trigger_bounce(uint8_t channel, bool at_max);
void ui_show_status(const char* title, const char* subtitle);
