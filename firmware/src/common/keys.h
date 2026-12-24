#pragma once
// Key logic with no hardware dependency, so it can be tested on a PC.
#include <stdint.h>
#include <string.h>

namespace hitbox {

constexpr unsigned kMuxes = 2, kAddresses = 16, kHall = kMuxes * kAddresses;
constexpr unsigned kDigital = 3;  // Select, Start, Home
constexpr int kMinSpan = 120;     // Samples are 4x a 12-bit reading, so this is 30 ADC counts.
constexpr int kHysteresis = 60;   // Per mille of the calibrated travel.
constexpr int kTopZone = 50;      // Always released this close to the rest position.

// 1..16 are HID buttons. Buttons 1..13 match the earlier Bluetooth firmware.
enum Function : uint8_t { None = 0, Up = 17, Down = 18, Left = 19, Right = 20, FunctionCount = 21 };

constexpr const char* kFunctionNames[FunctionCount] = {
    "none", "a", "b", "x", "y", "lb", "rb", "lt", "rt", "select", "start",
    "l3", "r3", "a1", "home", "b15", "b16", "up", "down", "left", "right"};

inline int functionByName(const char* name) {
    for (int i = 0; i < FunctionCount; ++i)
        if (!strcmp(name, kFunctionNames[i])) return i;
    return -1;
}

// Default key functions by multiplexer channel, C0 upwards.
constexpr uint8_t kLeftDefaults[] = {Left, Down, Right, Up};
constexpr uint8_t kRightDefaults[] = {3, 4, 6, 5, 1, 2, 8, 7, Up};  // x y rb lb / a b rt lt / right thumb
constexpr unsigned kSecondUp = kAddresses + 8;                      // The right-thumb key

struct KeyConfig {
    uint16_t rest = 0, bottom = 0;
    uint8_t function = None;
    uint8_t point = 50;  // Actuation point, percent of travel.
};

inline bool calibrated(const KeyConfig& key) {
    const int span = int(key.bottom) - int(key.rest);
    return key.function != None && (span >= kMinSpan || span <= -kMinSpan);
}

// 0 = released, 1000 = fully pressed. Either magnet orientation works.
inline int travel(const KeyConfig& key, int sample) {
    const int t = (sample - int(key.rest)) * 1000 / (int(key.bottom) - int(key.rest));
    return t < 0 ? 0 : t > 1000 ? 1000 : t;
}

// Tournament rules may forbid two keys for one direction, so the right-thumb Up can be switched off.
inline bool enabled(unsigned index, const KeyConfig& key, bool secondUp) {
    return secondUp || index != kSecondUp || key.function != Up;
}

struct KeyState {
    bool pressed = false;
    int extreme = 0;

    // rapid = 0: fixed actuation point with hysteresis.
    // rapid > 0: release after moving up by that percentage, press again after moving down by it.
    bool update(const KeyConfig& key, int sample, unsigned rapid) {
        if (!calibrated(key)) return pressed = false;
        const int t = travel(key, sample), point = key.point * 10, step = int(rapid) * 10;
        if (!step) {
            pressed = pressed ? t > point - kHysteresis : t >= point;
            extreme = t;
        } else if (pressed) {
            if (t > extreme) extreme = t;
            if (t <= extreme - step || t <= kTopZone) { pressed = false; extreme = t; }
        } else {
            if (t < extreme) extreme = t;
            if (t >= point && t >= extreme + step) { pressed = true; extreme = t; }
        }
        return pressed;
    }
};

struct Debounced {
    bool candidate = false, pressed = false;
    uint32_t changedAt = 0;
    bool update(bool down, uint32_t now) {
        if (down != candidate) { candidate = down; changedAt = now; }
        if (now - changedAt >= 5) pressed = candidate;
        return pressed;
    }
};

// 16 buttons, then an eight-way hat (8 = neutral).
struct __attribute__((packed)) Report {
    uint16_t buttons = 0;
    uint8_t hat = 8;
    bool operator==(const Report& o) const { return buttons == o.buttons && hat == o.hat; }
    bool operator!=(const Report& o) const { return !(*this == o); }
};
static_assert(sizeof(Report) == 3, "wire format");

// `functions` has bit n set when any key mapped to function n is held.
inline Report makeReport(uint32_t functions) {
    auto held = [&](unsigned f) { return int((functions >> f) & 1); };
    Report report;
    report.buttons = uint16_t(functions >> 1);
    // Opposite directions cancel out.
    constexpr uint8_t directions[3][3] = {{7, 0, 1}, {6, 8, 2}, {5, 4, 3}};
    report.hat = directions[held(Down) - held(Up) + 1][held(Right) - held(Left) + 1];
    return report;
}

}  // namespace hitbox
