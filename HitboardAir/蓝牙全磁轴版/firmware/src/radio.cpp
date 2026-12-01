#include "radio.h"
#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEHIDDevice.h>
#include <Preferences.h>
#include <atomic>

namespace {
uint8_t descriptor[] = {
    0x05,0x01, 0x09,0x05, 0xa1,0x01, 0x85,0x01,  // Desktop / Game Pad, report ID 1
    0x05,0x09, 0x19,0x01, 0x29,0x0d,               // Buttons 1..13
    0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x0d, 0x81,0x02,
    0x75,0x03, 0x95,0x01, 0x81,0x03,               // Padding to 16 bits
    0x05,0x01, 0x09,0x39, 0x15,0x00, 0x25,0x07,   // Eight-position hat, 0 = up
    0x35,0x00, 0x46,0x3b,0x01, 0x65,0x14,         // Physical 0..315 degrees
    0x75,0x04, 0x95,0x01, 0x81,0x42,               // Null state allowed; 8 = neutral
    0x75,0x04, 0x95,0x01, 0x81,0x03, 0xc0
};

BLECharacteristic* input;
BLE2902* notifications;
Preferences subscriptions;
bool storeSubscriptions;
char peerKey[13]{};
std::atomic<bool> connected{false};
std::atomic<bool> resync{true};

class Connections : public BLEServerCallbacks {
    void onConnect(BLEServer* server, esp_ble_gatts_cb_param_t* event) override {
        const auto* address = event->connect.remote_bda;
        snprintf(peerKey, sizeof(peerKey), "%02x%02x%02x%02x%02x%02x", address[0], address[1],
                 address[2], address[3], address[4], address[5]);
        notifications->setNotifications(storeSubscriptions && subscriptions.getBool(peerKey, false));
        connected = true;
        resync = true;
        server->updateConnParams(event->connect.remote_bda, 6, 12, 0, 400);
    }
    void onDisconnect(BLEServer* server) override {
        connected = false;
        resync = true;
        server->startAdvertising();
    }
};

class SubscriptionChanges : public BLEDescriptorCallbacks {
    void onWrite(BLEDescriptor*) override {
        const bool enabled = notifications->getNotifications();
        if (storeSubscriptions && peerKey[0] && subscriptions.getBool(peerKey, false) != enabled)
            subscriptions.putBool(peerKey, enabled);
        resync = true;
    }
};

class Transmission : public BLECharacteristicCallbacks {
public:
    bool accepted = false;
    void onStatus(BLECharacteristic*, Status result, uint32_t) override {
        accepted = result == SUCCESS_NOTIFY;
    }
} transmission;
}

void beginRadio() {
    BLEDevice::init("Hitboard Air S3");
    storeSubscriptions = subscriptions.begin("hid-subscribe", false);
    BLEDevice::setEncryptionLevel(ESP_BLE_SEC_ENCRYPT);
    static BLESecurity security;
    security.setAuthenticationMode(ESP_LE_AUTH_REQ_SC_BOND);
    security.setCapability(ESP_IO_CAP_NONE);
    security.setInitEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);
    security.setRespEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);
    BLEServer* server = BLEDevice::createServer();
    static Connections callbacks;
    server->setCallbacks(&callbacks);

    static BLEHIDDevice hid(server);
    hid.manufacturer()->setValue("Hitboard DIY");
    hid.pnp(2, 0xffff, 0x0100, 0x0001); // Private prototype, no commercial controller VID.
    hid.hidInfo(0, 2);
    hid.reportMap(descriptor, sizeof(descriptor));
    input = hid.inputReport(1);
    notifications = static_cast<BLE2902*>(input->getDescriptorByUUID((uint16_t)0x2902));
    static SubscriptionChanges subscriptionChanges;
    notifications->setCallbacks(&subscriptionChanges);
    hitboard::Report initial;
    input->setValue(initial.data, sizeof(initial.data));
    input->setCallbacks(&transmission);
    // The gamepad has no fuel gauge. Leave battery level unpopulated rather than
    // supplying a fictitious percentage when the host discovers the battery service.
    hid.startServices();
    auto* advertising = server->getAdvertising();
    advertising->setAppearance(HID_GAMEPAD);
    advertising->addServiceUUID(hid.hidService()->getUUID());
    advertising->setScanResponse(true);
    advertising->start();
}

void sendState(hitboard::Report report) {
    static hitboard::Report previous;
    static uint32_t lastSent = 0;
    static uint32_t lastAttempt = 0;
    static bool pending = true;
    if (!connected.load()) return;
    if (resync.exchange(false)) pending = true;
    const uint32_t now = millis();
    if (!pending && !memcmp(previous.data, report.data, sizeof(report.data)) && now - lastSent < 250) return;
    if (pending && now - lastAttempt < 8) return;
    lastAttempt = now;
    transmission.accepted = false;
    input->setValue(report.data, sizeof(report.data));
    input->notify();
    pending = !transmission.accepted;
    if (!pending) {
        previous = report;
        lastSent = now;
    }
}
