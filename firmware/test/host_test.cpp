// PC tests for the key logic and the two-link merge. Build: g++ -std=c++17 -O2 -Wall -Wextra test/host_test.cpp -o /tmp/t && /tmp/t
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <random>
#include "../src/common/link.h"
using namespace hitbox;

#define CHECK(x) do { if (!(x)) { printf("FAILED line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static Packet statePacket(uint32_t session, uint32_t sequence, uint16_t buttons) {
    Packet p;
    p.header.session = session;
    p.header.sequence = sequence;
    StateBody b;
    b.report.buttons = buttons;
    p.set(Type::State, b);
    return p;
}

static void testReport() {
    for (uint32_t bits = 0; bits < 1u << 20; ++bits) {
        const Report r = makeReport(bits << 1);
        CHECK(r.buttons == (bits & 0xffff));
        const int up = bits >> 16 & 1, down = bits >> 17 & 1, left = bits >> 18 & 1, right = bits >> 19 & 1;
        int x = 0, y = 0;
        if (r.hat < 8) {
            constexpr int hx[] = {0, 1, 1, 1, 0, -1, -1, -1}, hy[] = {-1, -1, 0, 1, 1, 1, 0, -1};
            x = hx[r.hat]; y = hy[r.hat];
        } else CHECK(r.hat == 8);
        CHECK(x == right - left && y == down - up);
    }
}

static void testKeys() {
    for (int polarity : {1, -1}) {
        KeyConfig k;
        k.function = 1;
        k.rest = 8000;
        k.bottom = uint16_t(8000 + polarity * 1000);
        auto at = [&](int t) { return 8000 + polarity * t; };
        KeyState s;
        CHECK(!s.update(k, at(499), 0));
        CHECK(s.update(k, at(500), 0));
        CHECK(s.update(k, at(445), 0));   // Hysteresis holds.
        CHECK(!s.update(k, at(440), 0));
        CHECK(!s.update(k, at(-300), 0));

        s = KeyState();
        CHECK(!s.update(k, at(0), 10));
        CHECK(s.update(k, at(500), 10));
        CHECK(s.update(k, at(1100), 10));  // Overshoot is clamped to the bottom.
        CHECK(s.update(k, at(910), 10));
        CHECK(!s.update(k, at(900), 10));
        CHECK(!s.update(k, at(850), 10));
        CHECK(!s.update(k, at(940), 10));
        CHECK(s.update(k, at(950), 10));
        CHECK(!s.update(k, at(0), 10));

        // A still key with noise below the hysteresis must not chatter.
        std::mt19937 rng(1);
        s = KeyState();
        int changes = 0;
        bool last = false;
        for (int i = 0; i < 100000; ++i) {
            const bool now = s.update(k, at(500 + int(rng() % 51) - 25), 0);
            changes += now != last;
            last = now;
        }
        CHECK(changes == 1);
    }
    KeyConfig weak;
    weak.function = 1; weak.rest = 8000; weak.bottom = 8000 + kMinSpan - 1;
    KeyState s;
    CHECK(!s.update(weak, 16000, 0));
}

static void testFraming() {
    std::mt19937 rng(2);
    Deframer d;
    Packet out;
    unsigned good = 0, corrupted = 0;
    for (uint32_t n = 1; n <= 20000; ++n) {
        uint8_t bytes[kMaxFrame];
        size_t length = frame(statePacket(7, n, uint16_t(n)), bytes);
        const bool damage = rng() % 4 == 0;
        if (damage) { bytes[rng() % length] ^= uint8_t(1 + rng() % 255); ++corrupted; }
        auto feed = [&](uint8_t byte) {
            if (!d.push(byte, out)) return;
            CHECK(out.header.session == 7 && out.get<StateBody>().report.buttons == uint16_t(out.header.sequence));
            ++good;
        };
        for (unsigned i = rng() % 6; i--;) feed(uint8_t(rng()));
        for (size_t i = 0; i < length; ++i) feed(bytes[i]);
    }
    // Noise can look like a frame start and delay its neighbours, but most intact frames survive.
    printf("framing: %u intact, %u decoded\n", 20000 - corrupted, good);
    CHECK(good <= 20000 - corrupted && good > (20000 - corrupted) * 9 / 10);
}

static void testMergeEdges() {
    Merger m;
    CHECK(m.report(0) == Report());
    m.state(statePacket(1, 0xffffffff, 1), Link::Radio, 10);
    m.state(statePacket(1, 0, 2), Link::Wire, 11);           // Sequence wraps.
    CHECK(m.report(11).buttons == 2);
    m.state(statePacket(1, 0xffffffff, 1), Link::Radio, 12); // Late copy must not undo it.
    CHECK(m.report(12).buttons == 2);
    m.state(statePacket(2, 5, 4), Link::Wire, 13);           // Controller restarted.
    CHECK(m.report(13).buttons == 4);
    CHECK(m.report(112).buttons == 4 && m.report(113) == Report());
}

struct Delivery { uint32_t at; Packet packet; Link link; };

// Runs the real pacer, framing and merge at 1 ms steps against a modelled channel.
static void testSwitching(double radioLoss, bool bounce) {
    std::mt19937 rng(3);
    std::uniform_real_distribution<> chance(0, 1);
    Merger merger;
    RadioPacer pacer;
    Deframer deframer;
    std::deque<Delivery> air;
    uint16_t held = 0;
    uint32_t sequence = 0, radioFree = 0, nextChange = 20, nextDock = 500, bounceUntil = 0, wrongSince = 0;
    bool docked = false, wrong = false;
    unsigned changes = 0, switches = 0, worst = 0;
    const uint32_t total = 600000;
    for (uint32_t now = 1; now < total; ++now) {
        if (now >= nextChange) { held ^= uint16_t(1u << rng() % 16); ++changes; nextChange = now + 15 + rng() % 60; }
        if (now >= nextDock) { docked = !docked; ++switches; nextDock = now + 200 + rng() % 800; bounceUntil = bounce ? now + 20 : 0; }
        const Packet p = statePacket(9, ++sequence, held);
        const bool contact = now < bounceUntil ? chance(rng) < 0.5 : docked;
        if (contact) {
            uint8_t bytes[kMaxFrame];
            size_t length = frame(p, bytes);
            if (now < bounceUntil && chance(rng) < 0.5) length = rng() % length;  // Contact breaks mid-frame.
            Packet out;
            for (size_t i = 0; i < length; ++i) if (deframer.push(bytes[i], out)) merger.state(out, Link::Wire, now);
        }
        if (pacer.due(p.get<StateBody>().report, now, now < radioFree)) {
            const uint32_t airtime = 1 + rng() % 3;
            radioFree = now + airtime;
            if (chance(rng) >= radioLoss) air.push_back({now + airtime, p, Link::Radio});
        }
        while (!air.empty() && air.front().at <= now) { merger.state(air.front().packet, air.front().link, now); air.pop_front(); }
        const bool bad = merger.report(now).buttons != held;
        if (bad && !wrong) wrongSince = now;
        if (bad && now - wrongSince + 1 > worst) worst = now - wrongSince + 1;
        wrong = bad;
    }
    printf("switching: loss %.0f%%, bounce %d: %u changes, %u dock events, longest mismatch %u ms\n",
           radioLoss * 100, bounce, changes, switches, worst);
    CHECK(worst < (radioLoss > 0.1 ? 50u : 25u));
}

static void testUpKeys() {
    KeyConfig keys[kHall];
    for (unsigned i = 0; i < sizeof(kLeftDefaults); ++i) keys[i].function = kLeftDefaults[i];
    for (unsigned i = 0; i < sizeof(kRightDefaults); ++i) keys[kAddresses + i].function = kRightDefaults[i];
    auto hat = [&](std::initializer_list<unsigned> held, bool secondUp) {
        uint32_t functions = 0;
        for (unsigned i : held)
            if (enabled(i, keys[i], secondUp)) functions |= 1UL << keys[i].function;
        return makeReport(functions).hat;
    };
    CHECK(keys[kSecondUp].function == Up);
    CHECK(hat({3}, true) == 0 && hat({kSecondUp}, true) == 0 && hat({3, kSecondUp}, true) == 0);
    CHECK(hat({1, kSecondUp}, true) == 8);  // Down and Up cancel out
    CHECK(hat({2, kSecondUp}, true) == 1);  // Up-right
    CHECK(hat({3}, false) == 0 && hat({kSecondUp}, false) == 8 && hat({1, kSecondUp}, false) == 4);
    keys[kSecondUp].function = 13;          // Remapped, so the switch no longer applies
    CHECK(enabled(kSecondUp, keys[kSecondUp], false));
    // LP and LK together, the main one-finger input
    CHECK(makeReport(1UL << keys[16].function | 1UL << keys[20].function).buttons == (1 << 2 | 1 << 0));
}

int main() {
    testUpKeys();
    testReport();
    testKeys();
    testFraming();
    testMergeEdges();
    testSwitching(0, false);
    testSwitching(0.05, true);
    testSwitching(0.2, true);
    puts("ALL PASSED");
}
