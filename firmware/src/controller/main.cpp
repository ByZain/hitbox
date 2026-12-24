// Controller: scans the Hall keys and sends every state over the radio and, when docked, the wire.
#include <Arduino.h>
#include <atomic>
#include <driver/rtc_io.h>
#include <esp_mac.h>
#include <esp_random.h>
#include <esp_sleep.h>
#include "../common/radio.h"

using namespace hitbox;
namespace {

// GPIO1..10 are ADC1. ADC2 (GPIO11..20) is shared with Wi-Fi and is not used for analog here.
constexpr uint8_t kMuxOut[kMuxes] = {1, 2};         // Left half, right half
constexpr uint8_t kAddress[4] = {10, 11, 12, 13};   // Shared S0..S3
constexpr uint8_t kBattery = 4;                     // Battery through 100k / 100k
constexpr uint8_t kDockSense = 7;                   // Dock 5 V through 68k / 100k
constexpr uint8_t kDockTx = 8, kDockRx = 9;
constexpr uint8_t kSensorPower = 43;                // P-MOSFET gate, low = sensors on
constexpr uint8_t kButtons[kDigital] = {5, 6, 3};   // Select, Start, Home
constexpr uint8_t kButtonFunctions[kDigital] = {9, 10, 14};
constexpr uint8_t kStart = 6;
constexpr uint16_t kBatteryLow = 3400, kBatteryPresent = 2500;

struct Settings {
    uint16_t version = 3;
    uint8_t rapid = 0;         // Percent of travel, 0 = fixed actuation point
    uint8_t oversample = 1;    // Reads averaged per key
    uint8_t sleepMinutes = 10; // 0 = never
    uint8_t eco = 0;           // 1 = the radio listens only part of the time
    uint8_t secondUp = 1;      // 0 = the right-thumb Up key does nothing
    KeyConfig keys[kHall];
};

Preferences store;
bool storeReady = false;
Settings settings;
Pairing pairing;
KeyState keyStates[kHall];
Debounced buttons[kDigital], dock;
uint16_t samples[kHall];
bool calibrating = false, haveRest = false, docked = false;
uint32_t session, stateSequence = 0, textSequence = 0, scanMicros = 0;
uint16_t batteryMv = 0;
uint32_t activeAt = 0;
RadioPacer pacer;
Deframer deframer;
Dedupe commandDedupe;
std::atomic<bool> sending{false};
std::atomic<uint32_t> deliveredAt{0};
uint32_t sendStartedAt = 0;
QueueHandle_t incoming;
String output;

// Channels follow the physical key order, left to right. Change them with `map` without reflashing.
void defaultSettings() {
    settings = Settings();
    for (unsigned i = 0; i < sizeof(kLeftDefaults); ++i) settings.keys[i].function = kLeftDefaults[i];
    for (unsigned i = 0; i < sizeof(kRightDefaults); ++i) settings.keys[kAddresses + i].function = kRightDefaults[i];
}

bool valid(const Settings& s) {
    if (s.version != 3 || s.eco > 1 || s.secondUp > 1 || s.rapid > 50 || s.oversample < 1 || s.oversample > 4) return false;
    for (const auto& key : s.keys)
        if (key.function >= FunctionCount || key.point < 10 || key.point > 90) return false;
    return true;
}

void loadSettings() {
    if (!storeReady || store.getBytesLength("keys") != sizeof(settings) ||
        store.getBytes("keys", &settings, sizeof(settings)) != sizeof(settings) || !valid(settings))
        defaultSettings();
    calibrating = false;
    haveRest = false;
    for (auto& state : keyStates) state = KeyState();
}

void scan(unsigned reads) {
    const uint32_t started = micros();
    for (unsigned a = 0; a < kAddresses; ++a) {
        bool used[kMuxes], any = false;
        for (unsigned m = 0; m < kMuxes; ++m) any |= used[m] = settings.keys[m * kAddresses + a].function != None;
        if (!any) continue;
        for (unsigned b = 0; b < 4; ++b) digitalWrite(kAddress[b], (a >> b) & 1);
        delayMicroseconds(10);
        for (unsigned m = 0; m < kMuxes; ++m) {
            if (!used[m]) continue;
            uint32_t sum = 0;
            for (unsigned i = 0; i < reads; ++i) sum += analogRead(kMuxOut[m]);
            samples[m * kAddresses + a] = uint16_t(sum * 4 / reads);
        }
    }
    scanMicros = micros() - started;
}

void applyEco() {
    // Sending wakes the radio at any time. Only commands from the receiver can be missed.
    esp_now_set_wake_window(settings.eco ? 25 : 65535);
    esp_wifi_connectionless_module_set_wake_interval(settings.eco ? 100 : ESP_WIFI_CONNECTIONLESS_INTERVAL_DEFAULT_MODE);
    esp_wifi_set_ps(settings.eco ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
}

void average(uint16_t* result) {
    uint32_t sums[kHall] = {};
    for (unsigned pass = 0; pass < 24; ++pass) {
        scan(4);
        for (unsigned i = 0; i < kHall; ++i) sums[i] += samples[i];
        delay(1);
    }
    for (unsigned i = 0; i < kHall; ++i) result[i] = uint16_t((sums[i] + 12) / 24);
}

void onSent(const esp_now_send_info_t*, esp_now_send_status_t status) {
    if (status == ESP_NOW_SEND_SUCCESS) deliveredAt = millis();
    sending = false;
}
void onRadio(const esp_now_recv_info_t* info, const uint8_t* data, int length) {
    Packet packet;
    if (memcmp(info->src_addr, pairing.mac, 6) || !packet.decode(data, length)) return;
    if (packet.header.type == Type::Text) xQueueSend(incoming, &packet, 0);
}

bool radioBusy(uint32_t now) {
    // A lost callback must not stop the radio for good.
    if (sending && now - sendStartedAt > 50) sending = false;
    return !pairing.valid() || sending;
}
void sendRadio(const Packet& packet, uint32_t now) {
    uint8_t bytes[kMaxPacket];
    const size_t length = packet.encode(bytes);
    sendStartedAt = now;
    sending = true;
    if (esp_now_send(pairing.mac, bytes, length) != ESP_OK) sending = false;
}
void sendWire(const Packet& packet) {
    uint8_t bytes[kMaxFrame];
    const size_t length = frame(packet, bytes);
    if (Serial1.availableForWrite() >= int(length)) Serial1.write(bytes, length);
}

void print(const char* format, ...) {
    char line[160];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (Serial) Serial.print(line);
    if (output.length() < 4096) output += line;
}

void status() {
    print("dock=%s radio=%s channel=%u battery=%umV scan=%luus\n", docked ? "wired" : "no",
          millis() - deliveredAt < 100 && deliveredAt ? "ok" : "no", pairing.channel, batteryMv, (unsigned long)scanMicros);
    print("rapid=%u%% avg=%u sleep=%umin eco=%u up2=%u mode=%s\n", settings.rapid, settings.oversample, settings.sleepMinutes, settings.eco, settings.secondUp,
          calibrating ? "calibrating" : "play");
    for (unsigned i = 0; i < kHall; ++i) {
        const auto& key = settings.keys[i];
        if (key.function != None)
            print("%u:%s point=%u%% %s%s\n", i, kFunctionNames[key.function], key.point, calibrated(key) ? "ok" : "NOT CALIBRATED",
                  enabled(i, key, settings.secondUp) ? "" : " OFF");
    }
}
void help() {
    print("status | raw | rest | press N | map N name | point N 10..90 | rapid 0..50 | avg 1..4 | sleep 0..240 | eco 0|1 | up2 0|1\n");
    print("save | reload | defaults   (N: 0-15 left half, 16-31 right half)\nnames:");
    for (auto name : kFunctionNames) print(" %s", name);
    print("\n");
}

void command(char* line) {
    char* context = nullptr;
    const char* name = strtok_r(line, " \t\r\n", &context);
    if (!name) return;
    const char* first = strtok_r(nullptr, " \t\r\n", &context);
    const char* second = strtok_r(nullptr, " \t\r\n", &context);
    auto number = [](const char* text) {
        char* end;
        const long value = text ? strtol(text, &end, 10) : -1;
        return text && *text && !*end && value >= 0 && value <= 255 ? int(value) : -1;
    };
    const int n = number(first), value = number(second);
    const bool key = n >= 0 && n < int(kHall);
    activeAt = millis();
    if (!strcmp(name, "status")) status();
    else if (!strcmp(name, "raw")) {
        scan(4);
        for (unsigned i = 0; i < kHall; ++i)
            if (settings.keys[i].function != None) print("%u=%u ", i, samples[i]);
        print("\n");
    } else if (!strcmp(name, "rest")) {
        calibrating = true;
        uint16_t values[kHall];
        average(values);
        for (unsigned i = 0; i < kHall; ++i) settings.keys[i].rest = settings.keys[i].bottom = values[i];
        haveRest = true;
        print("Rest captured. Hold each key down and send press N, then save.\n");
    } else if (!strcmp(name, "press") && key && settings.keys[n].function != None) {
        if (!haveRest && !calibrated(settings.keys[n])) { print("Release all keys and send rest first.\n"); return; }
        calibrating = true;
        uint16_t values[kHall];
        average(values);
        if (abs(int(values[n]) - int(settings.keys[n].rest)) < kMinSpan) {
            print("Rejected %d: rest=%u pressed=%u. Check magnet, wiring and supply.\n", n, settings.keys[n].rest, values[n]);
            return;
        }
        settings.keys[n].bottom = values[n];
        print("Captured %d: rest=%u pressed=%u\n", n, settings.keys[n].rest, values[n]);
    } else if (!strcmp(name, "map") && key && second && functionByName(second) >= 0) {
        settings.keys[n].function = uint8_t(functionByName(second));
        print("%d -> %s. Send save.\n", n, second);
    } else if (!strcmp(name, "point") && key && value >= 10 && value <= 90) {
        settings.keys[n].point = uint8_t(value);
        print("%d actuates at %d%%. Send save.\n", n, value);
    } else if (!strcmp(name, "rapid") && n >= 0 && n <= 50) {
        settings.rapid = uint8_t(n);
        print("rapid=%d%%. Send save.\n", n);
    } else if (!strcmp(name, "avg") && n >= 1 && n <= 4) {
        settings.oversample = uint8_t(n);
        print("avg=%d. Send save.\n", n);
    } else if (!strcmp(name, "sleep") && n >= 0 && n <= 240) {
        settings.sleepMinutes = uint8_t(n);
        print("sleep=%dmin. Send save.\n", n);
    } else if (!strcmp(name, "eco") && (n == 0 || n == 1)) {
        settings.eco = uint8_t(n);
        applyEco();
        print("eco=%d. Send save.\n", n);
    } else if (!strcmp(name, "up2") && (n == 0 || n == 1)) {
        settings.secondUp = uint8_t(n);
        print("up2=%d. Send save.\n", n);
    } else if (!strcmp(name, "save")) {
        if (!storeReady || store.putBytes("keys", &settings, sizeof(settings)) != sizeof(settings)) {
            print("Save failed. Settings are only in memory.\n");
            return;
        }
        calibrating = false;
        print("Saved.\n");
    } else if (!strcmp(name, "reload")) { loadSettings(); applyEco(); print("Reloaded.\n"); }
    else if (!strcmp(name, "defaults")) { defaultSettings(); applyEco(); print("Defaults loaded, calibration cleared. Send save.\n"); }
    else help();
}

void pollConsole() {
    static char line[96];
    static size_t used = 0;
    while (Serial.available()) {
        const char c = char(Serial.read());
        if (c == '\n' || c == '\r') { line[used] = 0; if (used) command(line); used = 0; }
        else if (used < sizeof(line) - 1) line[used++] = c;
    }
}

void handle(const Packet& packet) {
    if (packet.header.type == Type::Text && commandDedupe.accept(packet.header)) {
        char line[kMaxText + 1];
        memcpy(line, packet.body, packet.bodyLength);
        line[packet.bodyLength] = 0;
        command(line);
    } else if (packet.header.type == Type::Pair && docked) {
        const auto body = packet.get<PairBody>();
        Pairing next;
        memcpy(next.mac, body.mac, 6);
        memcpy(next.key, body.key, 16);
        next.channel = body.channel;
        if (!next.valid() || next == pairing) return;
        const Pairing old = pairing;
        pairing = next;
        const bool ok = usePairing(pairing, old) && savePairing(store, pairing);
        print(ok ? "Paired, channel %u\n" : "Pairing failed, channel %u\n", pairing.channel);
    }
}

void pollDock(uint32_t now) {
    const bool present = dock.update(digitalRead(kDockSense), now);
    if (present != docked) {
        docked = present;
        activeAt = now;
        deframer.reset();
        // The contacts are exposed, so the pins are only driven while docked.
        if (docked) {
            Serial1.setTxBufferSize(1024);
            Serial1.begin(kWireBaud, SERIAL_8N1, kDockRx, kDockTx);
        } else {
            Serial1.end();
            pinMode(kDockTx, INPUT);
            pinMode(kDockRx, INPUT);
        }
    }
    if (!docked) return;
    Packet packet;
    while (Serial1.available())
        if (deframer.push(uint8_t(Serial1.read()), packet)) handle(packet);
    static uint32_t helloAt = 0;
    if (now - helloAt >= 250) {
        helloAt = now;
        HelloBody hello;
        esp_read_mac(hello.mac, ESP_MAC_WIFI_STA);
        packet.header = Header();
        packet.header.session = session;
        packet.set(Type::Hello, hello);
        sendWire(packet);
    }
}

void sendText(uint32_t now) {
    static uint32_t sentAt = 0;
    if (!output.length() || now - sentAt < 5) return;
    const bool radio = !radioBusy(now);
    if (!radio && !docked) {
        if (!pairing.valid()) output = "";
        return;
    }
    Packet packet;
    packet.header.type = Type::Text;
    packet.header.session = session;
    packet.header.sequence = ++textSequence;
    packet.bodyLength = uint8_t(min<size_t>(output.length(), kMaxText));
    memcpy(packet.body, output.c_str(), packet.bodyLength);
    if (docked) sendWire(packet);
    if (radio) sendRadio(packet, now);
    output.remove(0, packet.bodyLength);
    sentAt = now;
}

void sleepNow() {
    digitalWrite(kSensorPower, HIGH);
    esp_now_deinit();
    WiFi.mode(WIFI_OFF);
    while (digitalRead(kStart) == LOW) delay(10);
    // Wake on the Start button or on docking.
    rtc_gpio_pullup_en(gpio_num_t(kStart));
    rtc_gpio_pulldown_dis(gpio_num_t(kStart));
    esp_sleep_enable_ext1_wakeup(1ULL << kStart, ESP_EXT1_WAKEUP_ANY_LOW);
    esp_sleep_enable_ext0_wakeup(gpio_num_t(kDockSense), 1);
    esp_deep_sleep_start();
}

void checkPower(uint32_t now) {
    static uint32_t checkedAt = 0;
    static unsigned low = 0;
    if (now - checkedAt >= 1000) {
        checkedAt = now;
        batteryMv = uint16_t(analogReadMilliVolts(kBattery) * 2);
        low = batteryMv > kBatteryPresent && batteryMv < kBatteryLow ? low + 1 : 0;
    }
    if (docked) return;
    if (low >= 5 || (settings.sleepMinutes && now - activeAt >= settings.sleepMinutes * 60000UL)) sleepNow();
}

Report readKeys(uint32_t now) {
    uint32_t functions = 0;
    for (unsigned i = 0; i < kDigital; ++i)
        if (buttons[i].update(digitalRead(kButtons[i]) == LOW, now)) functions |= 1UL << kButtonFunctions[i];
    if (calibrating) return Report();
    scan(settings.oversample);
    for (unsigned i = 0; i < kHall; ++i)
        if (keyStates[i].update(settings.keys[i], samples[i], settings.rapid) && enabled(i, settings.keys[i], settings.secondUp))
            functions |= 1UL << settings.keys[i].function;
    return makeReport(functions);
}
}  // namespace

void setup() {
    // Hand the wake-up pins back from the RTC after deep sleep.
    rtc_gpio_deinit(gpio_num_t(kStart));
    rtc_gpio_deinit(gpio_num_t(kDockSense));
    pinMode(kSensorPower, OUTPUT);
    digitalWrite(kSensorPower, LOW);
    for (auto pin : kAddress) pinMode(pin, OUTPUT);
    for (auto pin : kButtons) pinMode(pin, INPUT_PULLUP);
    pinMode(kDockSense, INPUT);
    Serial.begin(115200);
    Serial.setTxTimeoutMs(0);
    analogReadResolution(12);
    analogSetAttenuation(ADC_11db);
    session = esp_random();
    incoming = xQueueCreate(8, sizeof(Packet));
    storeReady = store.begin("hitbox", false);
    loadSettings();
    pairing = loadPairing(store);
    if (!startRadio(onRadio, onSent)) print("Radio failed to start\n");
    else if (pairing.valid() && !usePairing(pairing, Pairing())) print("Stored pairing rejected\n");
    applyEco();
    activeAt = millis();
}

void loop() {
    static TickType_t tick = xTaskGetTickCount();
    static Report previous;
    const uint32_t now = millis();
    pollConsole();
    pollDock(now);
    Packet packet;
    while (xQueueReceive(incoming, &packet, 0)) handle(packet);

    const Report report = readKeys(now);
    if (report != previous || report != Report()) activeAt = now;
    previous = report;

    StateBody body;
    body.report = report;
    body.batteryMv = batteryMv;
    packet.header = Header();
    packet.header.session = session;
    packet.header.sequence = ++stateSequence;
    packet.set(Type::State, body);
    if (docked) sendWire(packet);
    if (pacer.due(report, now, radioBusy(now))) sendRadio(packet, now);
    sendText(now);
    checkPower(now);
    // Always yields at least one tick when a scan runs over 1 ms.
    if (!xTaskDelayUntil(&tick, 1)) { vTaskDelay(1); tick = xTaskGetTickCount(); }
}
