#pragma once

#include <Arduino.h>
#include "protocol.h"
#include "device_logic.h"

void ble_transport_init(DeckState& state);
void ble_transport_loop(DeckState& state, NvsDirtyState& dirty, const DeviceHooks& hooks);
bool ble_transport_is_connected();
bool ble_transport_send(const String& json);
void ble_hid_send_consumer(uint16_t usage);
