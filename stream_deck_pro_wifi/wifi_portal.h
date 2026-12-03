#pragma once

#include <Arduino.h>
#include "protocol.h"

constexpr uint16_t COMPANION_WS_PORT = 8765;
constexpr const char* COMPANION_WS_PATH = "/ws";
constexpr const char* PORTAL_AP_NAME = "StreamDeck-Setup";
constexpr const char* DEVICE_NAME = "esp32-s3-deck";
constexpr const char* FW_VERSION = "1.0.0";

void wifi_portal_init(DeckState& state);
void wifi_portal_loop(DeckState& state);
bool wifi_portal_send(const String& json);
