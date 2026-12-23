// Receiver: stays plugged into the PC as one HID gamepad and merges the radio and the wire.
#include <Arduino.h>
#include <USB.h>
#include <USBCDC.h>
#include <USBHID.h>
#include <esp_mac.h>
#include <esp_random.h>
#include "../common/radio.h"

using namespace hitbox;
namespace {

constexpr uint8_t kDetect = 1;                 // Dock ID resistor, ADC1
constexpr uint8_t kPowerEnable = 2;            // Current-limited 5 V switch, high = on
constexpr uint8_t kDockTx = 5, kDockRx = 6;
constexpr uint32_t kChargerResetMs = 6UL * 3600 * 1000;
constexpr uint8_t kLed = 21;                   // WS2812 on ESP32-S3-Zero

const uint8_t kDescriptor[] = {
    0x05, 0x01, 0x09, 0x05, 0xa1, 0x01, 0x85, 0x01,  // Desktop / Game Pad, report ID 1
    0x05, 0x09, 0x19, 0x01, 0x29, 0x10,              // Buttons 1..16
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x10, 0x81, 0x02,
    0x05, 0x01, 0x09, 0x39, 0x15, 0x00, 0x25, 0x07,  // Eight-way hat, 0 = up
    0x35, 0x00, 0x46, 0x3b, 0x01, 0x65, 0x14,
    0x75, 0x04, 0x95, 0x01, 0x81, 0x42,              // 8 = neutral
    0x75, 0x04, 0x95, 0x01, 0x81, 0x03, 0xc0};

USBHID hid;
USBCDC console;
class Gamepad : public USBHIDDevice {
public:
    Gamepad() { hid.addDevice(this, sizeof(kDescriptor)); }
    uint16_t _onGetDescriptor(uint8_t* out) override {
        memcpy(out, kDescriptor, sizeof(kDescriptor));
        return sizeof(kDescriptor);
    }
} gamepad;

struct Arrival { Packet packet; Link link; };
Preferences store;
Pairing pairing;
Merger merger;
Dedupe textDedupe;
Deframer deframer;
QueueHandle_t arrivals;
uint32_t session, sequence = 0, lost = 0;
bool dockPower = false;
uint16_t detectMv = 0;

void onRadio(const esp_now_recv_info_t* info, const uint8_t* data, int length) {
    Arrival a;
    a.link = Link::Radio;
    if (memcmp(info->src_addr, pairing.mac, 6) || !a.packet.decode(data, length)) return;
    if (a.packet.header.type != Type::State && a.packet.header.type != Type::Text) return;
    if (!xQueueSend(arrivals, &a, 0)) ++lost;
}
void onSent(const esp_now_send_info_t*, esp_now_send_status_t) {}
void onWire() {
    static Arrival a;
    a.link = Link::Wire;
    while (Serial1.available())
        if (deframer.push(uint8_t(Serial1.read()), a.packet) && !xQueueSend(arrivals, &a, 0)) ++lost;
}
void sendWire(const Packet& packet) {
    uint8_t bytes[kMaxFrame];
    Serial1.write(bytes, frame(packet, bytes));
}

uint8_t quietChannel() {
    // Score 1, 6 and 11 by the access points heard on overlapping channels.
    int score[3] = {};
    const int found = WiFi.scanNetworks();
    for (int i = 0; i < found; ++i)
        for (int c = 0; c < 3; ++c)
            if (abs(WiFi.channel(i) - (1 + 5 * c)) < 4) score[c] += max(0, 100 + int(WiFi.RSSI(i)));
    WiFi.scanDelete();
    int best = 0;
    for (int c = 1; c < 3; ++c) if (score[c] < score[best]) best = c;
    return uint8_t(1 + 5 * best);
}

void adopt(const Pairing& next) {
    const Pairing old = pairing;
    pairing = next;
    const bool ok = usePairing(pairing, old) && savePairing(store, pairing);
    if (console) console.printf("Pairing %s, channel %u\n", ok ? "saved" : "FAILED", pairing.channel);
}

void hello(const HelloBody& body) {
    // Docking is the pairing step. A different controller replaces the previous one.
    if (!pairing.valid() || memcmp(pairing.mac, body.mac, 6)) {
        Pairing next;
        memcpy(next.mac, body.mac, 6);
        next.channel = store.getUChar("channel", 1);
        esp_fill_random(next.key, sizeof(next.key));
        adopt(next);
    }
    PairBody reply;
    esp_read_mac(reply.mac, ESP_MAC_WIFI_STA);
    reply.channel = pairing.channel;
    memcpy(reply.key, pairing.key, 16);
    Packet packet;
    packet.header.session = session;
    packet.set(Type::Pair, reply);
    sendWire(packet);
}

void command(char* line) {
    if (strncmp(line, "rx", 2) || (line[2] && line[2] != ' ')) {
        // Everything else belongs to the controller.
        Packet packet;
        packet.header.type = Type::Text;
        packet.header.session = session;
        packet.header.sequence = ++sequence;
        packet.bodyLength = uint8_t(strlen(line));
        memcpy(packet.body, line, packet.bodyLength);
        if (dockPower) sendWire(packet);
        uint8_t bytes[kMaxPacket];
        if (pairing.valid()) esp_now_send(pairing.mac, bytes, packet.encode(bytes));
        else if (!dockPower) console.println("No controller. Dock it once to pair.");
        return;
    }
    int channel = 0;
    if (sscanf(line, "rx channel %d", &channel) == 1 && (channel == 1 || channel == 6 || channel == 11)) {
        store.putUChar("channel", uint8_t(channel));
        if (pairing.valid()) {
            Pairing next = pairing;
            next.channel = uint8_t(channel);
            adopt(next);
        }
        console.println("Dock the controller to pass the new channel on.");
        return;
    }
    const uint32_t now = millis();
    console.printf("wire=%s radio=%s dock5V=%s detect=%umV channel=%u battery=%umV dropped=%lu\n",
                   merger.alive(Link::Wire, now) ? "ok" : "no", merger.alive(Link::Radio, now) ? "ok" : "no",
                   dockPower ? "on" : "off", detectMv, pairing.channel, merger.battery, (unsigned long)lost);
    console.println("rx status | rx channel 1|6|11 | anything else goes to the controller (try help)");
}

void pollConsole() {
    static char line[96];
    static size_t used = 0;
    while (console.available()) {
        const char c = char(console.read());
        if (c == '\n' || c == '\r') { line[used] = 0; if (used) command(line); used = 0; }
        else if (used < sizeof(line) - 1) line[used++] = c;
    }
}

void pollDock(uint32_t now) {
    // 10k up here and 10k down in the controller read as half of 3.3 V. An open
    // contact, a short or a stray metal object falls outside the window.
    static uint32_t checkedAt = 0;
    static unsigned matches = 0;
    if (now - checkedAt < 5) return;
    checkedAt = now;
    detectMv = uint16_t(analogReadMilliVolts(kDetect));
    const bool match = detectMv > 1350 && detectMv < 1950;
    if (!match) matches = 0;
    else if (matches < 20) ++matches;
    // The charger's safety timer (5 h by default) is too short for a large battery at 500 mA.
    // Removing its input power briefly resets it. The controller runs on battery and radio meanwhile.
    static uint32_t poweredAt = 0, pausedAt = 0;
    static bool paused = false;
    if (dockPower && now - poweredAt >= kChargerResetMs) { paused = true; pausedAt = now; }
    if (paused && now - pausedAt >= 1000) paused = false;
    const bool enable = matches >= 20 && !paused;
    if (enable && !dockPower) poweredAt = now;
    if (enable != dockPower) digitalWrite(kPowerEnable, dockPower = enable);
}

void showLink(uint32_t now) {
    static int shown = -1;
    const int state = merger.alive(Link::Wire, now) ? 2 : merger.alive(Link::Radio, now) ? 1 : 0;
    if (state == shown) return;
    shown = state;
    rgbLedWrite(kLed, state == 0 ? 8 : 0, state == 2 ? 8 : 0, state == 1 ? 8 : 0);
}
}  // namespace

void setup() {
    pinMode(kPowerEnable, OUTPUT);
    digitalWrite(kPowerEnable, LOW);
    analogSetAttenuation(ADC_11db);
    session = esp_random();
    arrivals = xQueueCreate(32, sizeof(Arrival));
    USB.productName("Hitbox Magnetic Receiver");
    USB.manufacturerName("Hitbox DIY");
    USB.usbPower(500);  // The dock can pass 500 mA on to the charger.
    hid.begin();
    console.begin();
    console.setTxTimeoutMs(5);
    USB.begin();
    store.begin("hitbox", false);
    pairing = loadPairing(store);
    const bool radio = startRadio(onRadio, onSent);
    if (radio && !store.isKey("channel")) store.putUChar("channel", quietChannel());
    if (radio && pairing.valid()) usePairing(pairing, Pairing());
    Serial1.setRxBufferSize(1024);
    Serial1.setTxBufferSize(1024);
    Serial1.begin(kWireBaud, SERIAL_8N1, kDockRx, kDockTx);
    pinMode(kDockRx, INPUT_PULLUP);
    Serial1.setRxTimeout(1);
    Serial1.onReceive(onWire, true);
}

void loop() {
    static Report sent;
    static bool synced = false;
    Arrival a;
    if (xQueueReceive(arrivals, &a, 1)) {
        do {
            if (a.packet.header.type == Type::State) merger.state(a.packet, a.link, millis());
            else if (a.packet.header.type == Type::Hello && a.link == Link::Wire) hello(a.packet.get<HelloBody>());
            else if (a.packet.header.type == Type::Text && textDedupe.accept(a.packet.header) && console)
                console.write(a.packet.body, a.packet.bodyLength);
        } while (xQueueReceive(arrivals, &a, 0));
    }
    const uint32_t now = millis();
    const Report report = merger.report(now);
    if (!hid.ready()) synced = false;
    else if ((!synced || report != sent) && hid.SendReport(1, &report, sizeof(report), 4)) {
        sent = report;
        synced = true;
    }
    pollConsole();
    pollDock(now);
    showLink(now);
}
