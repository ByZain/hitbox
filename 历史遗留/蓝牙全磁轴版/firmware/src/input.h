#pragma once
#include <stdint.h>

namespace hitboard {
constexpr unsigned hallCount = 15;
constexpr unsigned startInput = 15, selectInput = 16, inputCount = 17;
// Keep the NVS layout so existing main-key calibration survives an application update.
constexpr unsigned storedSlots = 17;
constexpr uint8_t neutral = 8;
constexpr int minimumTravel = 64;
constexpr uint16_t configVersion = 1;

struct Config {
    uint16_t version = configVersion;
    uint8_t layout = 15;
    uint8_t smoothing = 0;     // Weight of the new sample (percent). Zero bypasses the filter.
    uint32_t calibrated = 0;
    uint16_t rest[storedSlots]{};
    uint16_t bottom[storedSlots]{};
    uint8_t point[storedSlots]{};  // Zero selects the default midpoint.
    uint8_t haveRest = 0;
};

inline bool installed(int channel, int layout) {
    if (channel < 0 || channel >= static_cast<int>(hallCount)) return false;
    if (channel == 3 && layout < 15) return false;
    if (channel == 6 && layout == 13) return false;
    return true;
}

inline bool active(const Config& settings, unsigned channel, int sample) {
    if (!installed(channel, settings.layout) || !(settings.calibrated & (1UL << channel))) return false;
    const int span = settings.bottom[channel] - settings.rest[channel];
    const int distance = sample - settings.rest[channel];
    const int point = settings.point[channel] ? settings.point[channel] : 50;
    // Compare in signed travel space so either magnet orientation works.
    if (span >= minimumTravel) return distance * 100 >= span * point;
    if (span <= -minimumTravel) return distance * 100 <= span * point;
    return false;
}

inline uint8_t hat(bool left, bool down, bool right, bool up) {
    const int x = static_cast<int>(right) - left;
    const int y = static_cast<int>(down) - up;
    constexpr uint8_t directions[3][3] = {{7, 0, 1}, {6, neutral, 2}, {5, 4, 3}};
    return directions[y + 1][x + 1];
}

struct Report {
    uint8_t data[3] = {0, 0, neutral};
};

struct DebouncedButton {
    bool candidate = false;
    bool pressed = false;
    uint32_t changedAt = 0;

    bool update(bool down, uint32_t now) {
        if (down != candidate) {
            candidate = down;
            changedAt = now;
        }
        if (now - changedAt >= 5) pressed = candidate;
        return pressed;
    }
};

inline Report reportFor(uint32_t pressed) {
    // C0..C14 followed by the two digital buttons, Start and Select.
    constexpr uint8_t buttons[inputCount] = {0,0,0,11,3,1,13,4,2,6,8,5,7,0,12,10,9};
    uint16_t buttonMask = 0;
    for (unsigned i = 0; i < inputCount; ++i) {
        if (buttons[i] && (pressed & (1UL << i))) buttonMask |= 1U << (buttons[i] - 1);
    }
    Report report;
    report.data[0] = buttonMask & 0xff;
    report.data[1] = buttonMask >> 8;
    report.data[2] = hat(pressed & 1, pressed & 2, pressed & 4, pressed & (1UL << 13));
    return report;
}
}
