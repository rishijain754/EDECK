#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

inline uint32_t& sim_millis_storage() {
    static uint32_t now = 0;
    return now;
}

inline uint32_t millis() {
    return sim_millis_storage();
}

inline void sim_set_millis(uint32_t ms) {
    sim_millis_storage() = ms;
}

// GPIO / interrupt stubs for host-side testing of inputs.cpp
#ifndef INPUT_PULLUP
#define INPUT_PULLUP 0x05
#endif
#ifndef HIGH
#define HIGH 1
#endif
#ifndef LOW
#define LOW 0
#endif
#ifndef CHANGE
#define CHANGE 3
#endif
#ifndef IRAM_ATTR
#define IRAM_ATTR
#endif

inline uint8_t* sim_gpio_levels() {
    static uint8_t levels[64] = {
        1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,
        1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,
        1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1,
        1,1,1,1,1,1,1,1, 1,1,1,1,1,1,1,1
    };
    return levels;
}
inline void sim_set_pin(uint8_t pin, uint8_t level) {
    if (pin < 64) sim_gpio_levels()[pin] = level;
}
inline void pinMode(uint8_t, uint8_t) {}
inline uint8_t digitalRead(uint8_t pin) { return (pin < 64) ? sim_gpio_levels()[pin] : HIGH; }
inline int digitalPinToInterrupt(uint8_t pin) { return pin; }
inline void attachInterruptArg(int, void (*)(void*), void*, int) {}
inline void noInterrupts() {}
inline void interrupts() {}

template <typename T, typename A, typename B>
inline T constrain(T x, A low, B high) {
    if (x < static_cast<T>(low)) return static_cast<T>(low);
    if (x > static_cast<T>(high)) return static_cast<T>(high);
    return x;
}

class String {
public:
    String() = default;
    String(const char* s) : s_(s ? s : "") {}
    String(const std::string& s) : s_(s) {}

    size_t length() const { return s_.size(); }
    const char* c_str() const { return s_.c_str(); }
    bool isEmpty() const { return s_.empty(); }

    void trim() {
        size_t start = 0;
        while (start < s_.size() && std::isspace(static_cast<unsigned char>(s_[start]))) start++;
        size_t end = s_.size();
        while (end > start && std::isspace(static_cast<unsigned char>(s_[end - 1]))) end--;
        s_ = s_.substr(start, end - start);
    }

    bool startsWith(const char* prefix) const {
        if (!prefix) return false;
        size_t len = std::strlen(prefix);
        return s_.size() >= len && s_.compare(0, len, prefix) == 0;
    }

    bool endsWith(const char* suffix) const {
        if (!suffix) return false;
        size_t len = std::strlen(suffix);
        return s_.size() >= len && s_.compare(s_.size() - len, len, suffix) == 0;
    }

    int indexOf(char c, size_t from = 0) const {
        size_t pos = s_.find(c, from);
        return (pos == std::string::npos) ? -1 : static_cast<int>(pos);
    }

    int lastIndexOf(char c) const {
        size_t pos = s_.rfind(c);
        return (pos == std::string::npos) ? -1 : static_cast<int>(pos);
    }

    String substring(size_t begin, size_t end = std::string::npos) const {
        if (begin >= s_.size()) return String();
        if (end == std::string::npos || end <= begin) return String(s_.substr(begin));
        return String(s_.substr(begin, end - begin));
    }

    String& operator+=(char c) { s_.push_back(c); return *this; }
    String& operator+=(const char* rhs) { if (rhs) s_ += rhs; return *this; }
    String& operator+=(const String& rhs) { s_ += rhs.s_; return *this; }
    String operator+(const char* rhs) const { return String(s_ + (rhs ? rhs : "")); }
    String operator+(const String& rhs) const { return String(s_ + rhs.s_); }
    bool operator==(const String& rhs) const { return s_ == rhs.s_; }
    bool operator==(const char* rhs) const { return s_ == (rhs ? rhs : ""); }

    // ArduinoJson String integration helpers
    size_t write(uint8_t c) { s_.push_back(static_cast<char>(c)); return 1; }
    size_t write(const uint8_t* buf, size_t len) {
        s_.append(reinterpret_cast<const char*>(buf), len);
        return len;
    }
    const std::string& std_str() const { return s_; }

private:
    std::string s_;
};
