#include <Arduino.h>
#include <Preferences.h>
#include "input.h"
#include "radio.h"

using namespace hitboard;
namespace {
constexpr uint8_t addressPins[] = {10, 11, 12, 13};
constexpr uint8_t muxPin = 4, selectPin = 5, startPin = 6;
DebouncedButton startButton, selectButton;
Preferences storage;
bool storageReady = false;
bool calibrating = false;
Config settings;
uint16_t samples[hallCount]{};
float filtered[hallCount]{};
bool filterReady = false;

void scan(uint16_t* readings) {
    for (unsigned ch = 0; ch < hallCount; ++ch) {
        if (!installed(ch, settings.layout)) {
            readings[ch] = 0;
            continue;
        }
        for (unsigned b = 0; b < 4; ++b) digitalWrite(addressPins[b], (ch >> b) & 1);
        delayMicroseconds(10);
        analogRead(muxPin); // Discard the sample left by the previous mux channel.
        readings[ch] = analogRead(muxPin);
    }
}

void average(uint16_t* readings) {
    uint32_t sums[hallCount]{};
    for (unsigned pass = 0; pass < 24; ++pass) {
        scan(readings);
        for (unsigned ch = 0; ch < hallCount; ++ch) sums[ch] += readings[ch];
        delay(1);
    }
    for (unsigned ch = 0; ch < hallCount; ++ch) readings[ch] = (sums[ch] + 12) / 24;
}

void status() {
    Serial.printf("layout=%u smooth=%u rest=%s mode=%s; enabled:", settings.layout,
                  settings.smoothing, settings.haveRest ? "yes" : "no", calibrating ? "editing" : "play");
    for (unsigned ch = 0; ch < hallCount; ++ch) {
        if (installed(ch, settings.layout) && (settings.calibrated & (1UL << ch))) Serial.printf(" %u", ch);
    }
    Serial.println();
}

bool valid(const Config& c) {
    if (c.version != configVersion || c.layout < 13 || c.layout > 15 ||
        c.smoothing > 99 || c.haveRest > 1 || (c.calibrated >> storedSlots) ||
        (c.calibrated && !c.haveRest)) return false;
    for (unsigned ch = 0; ch < hallCount; ++ch) {
        if (c.rest[ch] > 4095 || c.bottom[ch] > 4095 || c.point[ch] > 90 ||
            (c.point[ch] && c.point[ch] < 10)) return false;
    }
    return true;
}

void loadConfig() {
    Config saved;
    settings = Config();
    if (storageReady && storage.getBytesLength("config") == sizeof(saved) &&
        storage.getBytes("config", &saved, sizeof(saved)) == sizeof(saved) && valid(saved)) {
        settings = saved;
        settings.calibrated &= (1UL << hallCount) - 1;
    }
    calibrating = false;
    filterReady = false;
}

void help() {
    Serial.println("help | status | raw | layout 13|14|15 | rest | press 0..14 | point channel 10..90 | smooth 0..99 | save | reload");
}

void command(char* line) {
    char* context = nullptr;
    const char* name = strtok_r(line, " \t", &context);
    if (!name) return;
    int args[2] = {-1, -1}, count = 0;
    for (char* token = strtok_r(nullptr, " \t", &context); token; token = strtok_r(nullptr, " \t", &context)) {
        char* end;
        long value = strtol(token, &end, 10);
        if (count >= 2 || *end || value < 0 || value > 99) { help(); return; }
        args[count++] = value;
    }
    const int ch = args[0];
    if (!strcmp(name, "help") && !count) help();
    else if (!strcmp(name, "status") && !count) status();
    else if (!strcmp(name, "raw") && !count) {
        scan(samples);
        for (unsigned i = 0; i < hallCount; ++i)
            if (installed(i, settings.layout)) Serial.printf("%u=%u ", i, samples[i]);
        Serial.printf("Start=%d Select=%d (1=pressed)\n", digitalRead(startPin)==LOW, digitalRead(selectPin)==LOW);
    } else if (!strcmp(name, "layout") && count == 1 && ch >= 13 && ch <= 15) {
        if (settings.layout != ch) {
            settings.layout = ch;
            settings.haveRest = 0;
            settings.calibrated = 0;
        }
        calibrating = true;
        status();
    } else if (!strcmp(name, "rest") && !count) {
        calibrating = true;
        sendState(Report());
        average(settings.rest);
        settings.haveRest = 1;
        settings.calibrated = 0;
        Serial.println("Rest captured. Hold each key down and send press N. End with save.");
    } else if (!strcmp(name, "press") && count == 1 && installed(ch, settings.layout)) {
        if (!settings.haveRest) { Serial.println("Release all keys and send rest first."); return; }
        calibrating = true;
        sendState(Report());
        average(samples);
        if (abs(static_cast<int>(samples[ch]) - settings.rest[ch]) < minimumTravel) {
            Serial.printf("Rejected %d: rest=%u sample=%u; check travel/magnet/OUT.\n", ch, settings.rest[ch], samples[ch]);
            return;
        }
        settings.bottom[ch] = samples[ch];
        settings.calibrated |= 1UL << ch;
        Serial.printf("Captured %d: rest=%u bottom=%u\n", ch, settings.rest[ch], settings.bottom[ch]);
    } else if (!strcmp(name, "point") && count == 2 && installed(ch, settings.layout) && args[1] >= 10 && args[1] <= 90) {
        settings.point[ch] = args[1];
        Serial.printf("Trigger %d = %d%% of its measured ADC span. Send save.\n", ch, args[1]);
    } else if (!strcmp(name, "smooth") && count == 1) {
        settings.smoothing = ch;
        filterReady = false;
        Serial.printf("EMA new sample weight = %d%% (0 bypasses). Send save.\n", ch);
    } else if (!strcmp(name, "save") && !count) {
        if (!storageReady || storage.putBytes("config", &settings, sizeof(settings)) != sizeof(settings)) {
            Serial.println("NVS write failed; settings are in RAM."); return;
        }
        calibrating = false;
        filterReady = false;
        Serial.println("Saved. Play mode.");
        status();
    } else if (!strcmp(name, "reload") && !count) {
        loadConfig();
        status();
    } else help();
}

void pollConsole() {
    static char line[64];
    static size_t used = 0;
    static bool overflow = false;
    while (Serial.available()) {
        const char c = Serial.read();
        if (c == '\r' || c == '\n') {
            if (!overflow && used) { line[used] = '\0'; command(line); }
            if (overflow) Serial.println("Line too long.");
            used = 0;
            overflow = false;
        } else if (used < sizeof(line)-1) line[used++] = c;
        else overflow = true;
    }
}
}

void setup() {
    Serial.begin(115200);
    for (auto pin : addressPins) { pinMode(pin, OUTPUT); digitalWrite(pin, LOW); }
    analogReadResolution(12);
    analogSetPinAttenuation(muxPin, ADC_11db);
    pinMode(selectPin, INPUT_PULLUP);
    pinMode(startPin, INPUT_PULLUP);
    storageReady = storage.begin("hitboard", false);
    loadConfig();
    beginRadio();  // Wi-Fi is never initialized.
    help();
    status();
}

void loop() {
    pollConsole();
    const uint32_t now = millis();
    const bool start = startButton.update(digitalRead(startPin) == LOW, now);
    const bool select = selectButton.update(digitalRead(selectPin) == LOW, now);
    uint32_t pressed = 0;
    if (!calibrating) {
        scan(samples);
        for (unsigned ch = 0; ch < hallCount; ++ch) {
            if (filterReady && settings.smoothing)
                filtered[ch] += 0.01f * settings.smoothing * (samples[ch] - filtered[ch]);
            else filtered[ch] = samples[ch];
            if (active(settings, ch, static_cast<int>(filtered[ch] + 0.5f))) pressed |= 1UL << ch;
        }
        if (start) pressed |= 1UL << startInput;
        if (select) pressed |= 1UL << selectInput;
        filterReady = true;
    }
    sendState(reportFor(pressed));
    delay(1);
}
