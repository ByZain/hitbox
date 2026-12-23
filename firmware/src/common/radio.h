#pragma once
// ESP-NOW setup shared by both ends.
#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "link.h"

namespace hitbox {

struct Pairing {
    uint8_t mac[6] = {};
    uint8_t channel = 0;  // 0 = not paired
    uint8_t key[16] = {};
    bool valid() const { return channel >= 1 && channel <= 11; }
    bool operator==(const Pairing& o) const { return !memcmp(this, &o, sizeof(*this)); }
};

inline Pairing loadPairing(Preferences& store) {
    Pairing p;
    if (store.getBytesLength("pair") != sizeof(p) || store.getBytes("pair", &p, sizeof(p)) != sizeof(p)) return Pairing();
    return p;
}
inline bool savePairing(Preferences& store, const Pairing& p) {
    return store.putBytes("pair", &p, sizeof(p)) == sizeof(p);
}

inline bool startRadio(esp_now_recv_cb_t onReceive, esp_now_send_cb_t onSent) {
    WiFi.persistent(false);
    if (!WiFi.mode(WIFI_STA)) return false;
    esp_wifi_set_ps(WIFI_PS_NONE);
    return esp_now_init() == ESP_OK && esp_now_register_recv_cb(onReceive) == ESP_OK &&
           esp_now_register_send_cb(onSent) == ESP_OK;
}

inline bool usePairing(const Pairing& p, const Pairing& old) {
    if (old.valid()) esp_now_del_peer(old.mac);
    if (!p.valid()) return false;
    if (esp_wifi_set_channel(p.channel, WIFI_SECOND_CHAN_NONE) != ESP_OK) return false;
    esp_now_peer_info_t peer{};
    memcpy(peer.peer_addr, p.mac, 6);
    memcpy(peer.lmk, p.key, 16);
    peer.channel = p.channel;
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = true;
    if (esp_now_add_peer(&peer) != ESP_OK) return false;
    // The default is 1 Mbps. A faster rate keeps each packet short.
    esp_now_rate_config_t rate{};
    rate.phymode = WIFI_PHY_MODE_11G;
    rate.rate = WIFI_PHY_RATE_12M;
    return esp_now_set_peer_rate_config(p.mac, &rate) == ESP_OK;
}

}  // namespace hitbox
