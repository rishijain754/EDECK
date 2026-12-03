#pragma once

#include <Arduino.h>

// ============================================================================
// ESP32-S3-DevKitC-1 Pinout
// Strictly avoids strapping pins (GPIO0, GPIO3, GPIO45, GPIO46),
// USB-OTG (GPIO19, GPIO20), and Octal PSRAM (GPIO35-37).
// ============================================================================

// OLED 1 (SSD1306 128x64 I2C on Wire)
constexpr uint8_t PIN_OLED1_SDA = 8;
constexpr uint8_t PIN_OLED1_SCL = 9;

// OLED 2 (SSD1306 128x64 I2C on Wire1)
constexpr uint8_t PIN_OLED2_SDA = 10;
constexpr uint8_t PIN_OLED2_SCL = 11;

constexpr uint8_t OLED_I2C_ADDR  = 0x3C;
constexpr uint16_t OLED_WIDTH    = 128;
constexpr uint16_t OLED_HEIGHT   = 64;
constexpr uint32_t OLED_I2C_FREQ = 100000;

// Rotary Encoder 1 (Hardware PCNT)
constexpr uint8_t PIN_ENC1_CLK = 4;
constexpr uint8_t PIN_ENC1_DT  = 5;
constexpr uint8_t PIN_ENC1_SW  = 6;

// Rotary Encoder 2 (Hardware PCNT)
constexpr uint8_t PIN_ENC2_CLK = 7;
constexpr uint8_t PIN_ENC2_DT  = 15;
constexpr uint8_t PIN_ENC2_SW  = 16;

// Momentary Switches (active-low with INPUT_PULLUP)
constexpr uint8_t PIN_SW1 = 17;
constexpr uint8_t PIN_SW2 = 18;

// Input timing
constexpr uint32_t BTN_DEBOUNCE_MS   = 25;
constexpr uint32_t BTN_LONG_PRESS_MS = 2000;
