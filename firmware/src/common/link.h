#pragma once
// Packet format, wire framing and the two-link merge. No hardware dependency.
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "keys.h"

namespace hitbox {

constexpr uint8_t kMagic = 0x48, kVersion = 1;
constexpr uint32_t kWireBaud = 1000000;
constexpr uint32_t kFailsafeMs = 100;  // Release everything after this long without a state.
constexpr uint32_t kLinkAliveMs = 30;
constexpr unsigned kMaxText = 180;

enum class Type : uint8_t { State = 1, Hello = 2, Pair = 3, Text = 4 };
enum class Link : uint8_t { Radio = 0, Wire = 1 };

struct __attribute__((packed)) Header {
    uint8_t magic = kMagic, version = kVersion;
    Type type = Type::State;
    uint32_t session = 0;  // Random per boot, so a restarted sender is not mistaken for an old one.
    uint32_t sequence = 0;
};
struct __attribute__((packed)) StateBody { Report report; uint16_t batteryMv = 0; };
struct __attribute__((packed)) HelloBody { uint8_t mac[6]; };
struct __attribute__((packed)) PairBody { uint8_t mac[6]; uint8_t channel; uint8_t key[16]; };

struct Packet {
    Header header;
    uint8_t body[kMaxText];
    uint8_t bodyLength = 0;

    size_t encode(uint8_t* out) const {
        memcpy(out, &header, sizeof(header));
        memcpy(out + sizeof(header), body, bodyLength);
        return sizeof(header) + bodyLength;
    }
    bool decode(const uint8_t* in, size_t length) {
        if (length < sizeof(header) || length > sizeof(header) + sizeof(body)) return false;
        memcpy(&header, in, sizeof(header));
        bodyLength = uint8_t(length - sizeof(header));
        memcpy(body, in + sizeof(header), bodyLength);
        if (header.magic != kMagic || header.version != kVersion) return false;
        switch (header.type) {
            case Type::State: return bodyLength == sizeof(StateBody);
            case Type::Hello: return bodyLength == sizeof(HelloBody);
            case Type::Pair: return bodyLength == sizeof(PairBody);
            case Type::Text: return bodyLength > 0;
        }
        return false;
    }
    template <class Body> void set(Type type, const Body& value) {
        header.type = type;
        bodyLength = sizeof(value);
        memcpy(body, &value, sizeof(value));
    }
    template <class Body> Body get() const {
        Body value;
        memcpy(&value, body, sizeof(value));
        return value;
    }
};
constexpr size_t kMaxPacket = sizeof(Header) + kMaxText;
constexpr size_t kMaxFrame = kMaxPacket + 5;

inline uint16_t crc16(const uint8_t* data, size_t length) {
    uint16_t crc = 0xffff;
    while (length--) {
        crc ^= uint16_t(*data++) << 8;
        for (int i = 0; i < 8; ++i) crc = crc & 0x8000 ? uint16_t(crc << 1) ^ 0x1021 : uint16_t(crc << 1);
    }
    return crc;
}

// A5 5A | length | packet | CRC16
inline size_t frame(const Packet& packet, uint8_t* out) {
    out[0] = 0xa5;
    out[1] = 0x5a;
    const size_t length = packet.encode(out + 3);
    out[2] = uint8_t(length);
    const uint16_t crc = crc16(out + 2, length + 1);
    out[3 + length] = uint8_t(crc >> 8);
    out[4 + length] = uint8_t(crc);
    return length + 5;
}

class Deframer {
public:
    // Feeds one byte. Returns true when `packet` holds a new valid packet.
    bool push(uint8_t byte, Packet& packet) {
        buffer_[used_++] = byte;
        for (;;) {
            if (used_ >= 1 && buffer_[0] != 0xa5) { drop(1); continue; }
            if (used_ >= 2 && buffer_[1] != 0x5a) { drop(1); continue; }
            if (used_ < 3) return false;
            const size_t length = buffer_[2];
            if (length < sizeof(Header) || length > kMaxPacket) { drop(1); continue; }
            if (used_ < length + 5) return false;
            const uint16_t crc = uint16_t(buffer_[3 + length] << 8 | buffer_[4 + length]);
            const bool good = crc == crc16(buffer_ + 2, length + 1) && packet.decode(buffer_ + 3, length);
            // After a bad frame resume one byte later, so a good frame inside it is still found.
            drop(good ? length + 5 : 1);
            if (good) return true;
        }
    }
    void reset() { used_ = 0; }

private:
    void drop(size_t count) {
        used_ -= count;
        memmove(buffer_, buffer_ + count, used_);
    }
    uint8_t buffer_[kMaxFrame];
    size_t used_ = 0;
};

// Accepts each packet once, whichever link delivers it first.
struct Dedupe {
    bool have = false;
    uint32_t session = 0, sequence = 0;
    bool accept(const Header& h) {
        if (have && h.session == session && int32_t(h.sequence - sequence) <= 0) return false;
        have = true;
        session = h.session;
        sequence = h.sequence;
        return true;
    }
};

// Receiver side. Both links always carry the same numbered states, so docking or
// undocking needs no switch-over step.
class Merger {
public:
    void state(const Packet& packet, Link link, uint32_t now) {
        seen_[int(link)] = true;
        at_[int(link)] = now;
        if (!dedupe_.accept(packet.header)) return;
        const auto body = packet.get<StateBody>();
        report_ = body.report;
        battery = body.batteryMv;
    }
    bool alive(Link link, uint32_t now) const { return seen_[int(link)] && now - at_[int(link)] < kLinkAliveMs; }
    Report report(uint32_t now) const {
        for (int i = 0; i < 2; ++i)
            if (seen_[i] && now - at_[i] < kFailsafeMs) return report_;
        return Report();
    }
    uint16_t battery = 0;

private:
    Dedupe dedupe_;
    Report report_;
    bool seen_[2] = {};
    uint32_t at_[2] = {};
};

// Controller side: every change goes out at once and is repeated, then a heartbeat follows.
class RadioPacer {
public:
    // Call every millisecond. `busy` means the previous packet is still being sent.
    bool due(const Report& report, uint32_t now, bool busy) {
        if (report != last_) { last_ = report; repeats_ = 3; }
        if (busy || (!repeats_ && now - sentAt_ < 4)) return false;
        if (repeats_) --repeats_;
        sentAt_ = now;
        return true;
    }

private:
    Report last_;
    unsigned repeats_ = 3;
    uint32_t sentAt_ = 0;
};

}  // namespace hitbox
