#include "SimpleDevices.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace labboard {

// ---------------------------------------------------------------- RAM ------
uint32_t Ram::read(uint32_t offset, AccessSize size) {
    offset &= kSize - 1;   // 64 KiB aliased through the window
    uint32_t v = 0;
    for (unsigned i = 0; i < static_cast<unsigned>(size); ++i)
        v |= uint32_t(mem_[(offset + i) & (kSize - 1)]) << (8 * i);
    return v;
}

void Ram::write(uint32_t offset, uint32_t value, AccessSize size) {
    offset &= kSize - 1;
    for (unsigned i = 0; i < static_cast<unsigned>(size); ++i)
        mem_[(offset + i) & (kSize - 1)] = uint8_t(value >> (8 * i));
}

void Ram::clear() { mem_.fill(0); }

// -------------------------------------------------------------- Timer ------
uint64_t Timer::steadyNowNs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count());
}

uint32_t Timer::counter() const {
    if (loaded_ == 0 || frequencyHz == 0) return loaded_;
    const uint64_t t = now();
    const uint64_t elapsedNs = t > startNs_ ? t - startNs_ : 0;
    const auto ticks = static_cast<uint64_t>((static_cast<unsigned __int128>(elapsedNs) * frequencyHz) / 1'000'000'000u);
    return ticks >= loaded_ ? 0 : static_cast<uint32_t>(loaded_ - ticks);
}

uint32_t Timer::read(uint32_t offset, AccessSize) {
    switch (offset & 0xff) {
    case 0x00: return counter();
    case 0x04: return frequencyHz;
    default:   return 0;
    }
}

void Timer::write(uint32_t offset, uint32_t value, AccessSize) {
    if ((offset & 0xff) != 0x00) return;     // only the counter is writable
    loaded_ = value;                         // 0 stops it; non-zero (re)starts the countdown
    startNs_ = now();
}

// --------------------------------------------------------------- UART ------
uint32_t Uart::read(uint32_t offset, AccessSize) {
    switch (offset & 0xff) {
    case 0x0: return rx.empty() ? 0 : 1;   // data in status
    case 0x4: return 0;                    // data out status: always ready
    case 0x8: {                            // data in: pop one byte
        if (rx.empty()) return 0;
        uint8_t b = rx.front();
        rx.pop_front();
        return b;
    }
    default: return 0;
    }
}

void Uart::write(uint32_t offset, uint32_t value, AccessSize) {
    if ((offset & 0xff) == 0xC) {
        const auto b = static_cast<uint8_t>(value & 0xff);
        txLog.push_back(static_cast<char>(b));
        if (txLog.size() > 64 * 1024) txLog.erase(0, txLog.size() - 32 * 1024);
        txFifo.push_back(b);
        if (txFifo.size() > 4096) txFifo.pop_front();   // nobody reading: keep the newest
    }
}

void Uart::reset() { rx.clear(); }

// ------------------------------------------------------------- Haptic ------
uint32_t Haptic::read(uint32_t offset, AccessSize) {
    switch (offset & 0xf) {
    case 0x0: return on ? 1 : 0;
    case 0x4: return 0xf00d;
    default:  return 0;
    }
}

void Haptic::write(uint32_t offset, uint32_t value, AccessSize) {
    if ((offset & 0xf) == 0) on = value & 1;
}

// ----------------------------------------------------------- Switches ------
uint32_t Switches::read(uint32_t offset, AccessSize) {
    switch (offset & 0xf) {
    case 0x0: {
        uint32_t v = 0;
        // Doc: [7:4] = SW1..SW4, [3:0] = SW5..SW8. Taken as ascending
        // (SW1 -> bit 4, SW5 -> bit 0). The doc doesn't say which end SW1 is,
        // so check this against a real board if a program disagrees.
        for (int i = 0; i < 8; ++i)
            if (in_.switches[i]) v |= 1u << (i < 4 ? 4 + i : i - 4);
        if (in_.joystickButtons[0]) v |= 1u << 8;
        if (in_.joystickButtons[1]) v |= 1u << 9;
        if (blueLed) v |= 1u << 11;
        return v;
    }
    case 0x4: return blueLed ? 1 : 0;
    default:  return 0xBAD;   // what the Verilog drives for undecoded offsets
    }
}

void Switches::write(uint32_t offset, uint32_t value, AccessSize) {
    if ((offset & 0xf) == 0x4) blueLed = value & 1;
}

// ----------------------------------------------------------- Joystick ------
uint32_t Joystick::read(uint32_t offset, AccessSize) {
    switch (offset & 0xffff) {
    case 0x0: return in_.joyX[0];
    case 0x4: return in_.joyY[0];
    case 0x8: return in_.joyX[1];
    case 0xC: return in_.joyY[1];
    default:  return 0;
    }
}

// ------------------------------------------------------------ Sensors ------
uint32_t Sensors::read(uint32_t offset, AccessSize) {
    const uint32_t device = (offset >> 12) & 0xf;
    const uint32_t reg = offset & 0xf;
    if (reg == 0x4) return 0;   // per-sensor status register: always idle here
    if (reg != 0x0) return 0;
    switch (device) {
    case 0: {   // temperature: 11-bit two's complement, 0.125 C per LSB
        float t = std::clamp(in_.temperatureC, -55.0f, 125.0f);
        auto raw = static_cast<int32_t>(std::lround(t / 0.125f));
        return static_cast<uint32_t>(raw) & 0x7ff;
    }
    case 1: return in_.light & 0x3fff;     // LDR, 14-bit
    case 2: return in_.magnetNear ? 1 : 0; // Hall effect
    default: return 0;
    }
}

} // namespace labboard
