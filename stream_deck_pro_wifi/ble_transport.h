#pragma once

#include <Arduino.h>
#include "protocol.h"

void ble_transport_init(DeckState& state);
void ble_transport_loop(DeckState& state);
bool ble_transport_is_connected();
bool ble_transport_send(const String& json);
void ble_hid_send_consumer(uint16_t usage);
