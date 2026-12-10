#include "SimpleDevices.h"
#include "Timing.h"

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
    // elapsed * f / 1e9 without a 128-bit divide (programs poll this in tight
    // loops): whole seconds and the remainder separately; the remainder is
    // < 2^30 and f < 2^32, so its product fits in 64 bits. Dividing by a
    // constant compiles to a multiply.
    constexpr uint64_t kNs = 1'000'000'000u;
    const uint64_t ticks = (elapsedNs / kNs) * frequencyHz + (elapsedNs % kNs) * frequencyHz / kNs;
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
    case 0x0: return txBusy_ ? 0 : 1;
    case 0x4: return txLast;
    case 0x8: { const bool full = rxFull; rxFull = false; return full ? 1 : 0; }   // cleared by the read
    case 0xC: return rxData;
    default:  return 0;
    }
}

void Uart::write(uint32_t offset, uint32_t value, AccessSize) {
    if ((offset & 0xff) != 0x4) return;
    if (txBusy_) { ++txDroppedWhileBusy; return; }   // didn't wait for TX ready
    const auto b = static_cast<uint8_t>(value & 0xff);
    txLast = b;
    txBusy_ = kCharCycles;
    txLog.push_back(static_cast<char>(b));
    if (txLog.size() > 64 * 1024) txLog.erase(0, txLog.size() - 32 * 1024);
    txFifo.push_back(b);
    if (txFifo.size() > 4096) txFifo.pop_front();   // nobody reading: keep the newest
}

void Uart::tick(uint64_t cycles) {
    txBusy_ = txBusy_ > cycles ? txBusy_ - cycles : 0;
    if (incoming.empty()) { rxWire_ = 0; return; }
    rxWire_ += cycles;
    while (rxWire_ >= kCharCycles && !incoming.empty()) {
        rxWire_ -= kCharCycles;
        if (rxFull) ++rxOverruns;       // previous byte never read: lost
        rxData = incoming.front();
        incoming.pop_front();
        rxFull = true;
    }
}

void Uart::reset() {
    incoming.clear();
    rxData = txLast = 0;
    rxFull = false;
    txBusy_ = rxWire_ = 0;
}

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
        v |= (blueLeds & 7u) << 11;
        return v;
    }
    case 0x4: return blueLeds & 7u;
    default:  return 0xBAD;   // what the Verilog drives for undecoded offsets
    }
}

void Switches::write(uint32_t offset, uint32_t value, AccessSize) {
    if ((offset & 0xf) == 0x4) blueLeds = value & 7u;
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
    if (device <= 1) stallFor(static_cast<uint32_t>(timing::i2cTransfer(3)));   // temp / LDR are read over I2C
    switch (device) {
    case 0: {   // temperature: 11-bit two's complement, 0.125 C per LSB
        float t = std::clamp(in_.temperatureC, -55.0f, 125.0f);
        auto raw = static_cast<int32_t>(std::lround(t / 0.125f));
        return static_cast<uint32_t>(raw) & 0x7ff;
    }
    case 1: return std::min<uint32_t>(in_.light, 1023); // LDR, 10-bit ADC
    case 2: return in_.magnetNear ? 1 : 0; // Hall effect
    default: return 0;
    }
}

// --------------------------------------------------------------- GPIO ------
uint32_t Gpio::read(uint32_t offset, AccessSize) {
    switch (offset & 0xff) {
    case 0x0: return output;
    case 0x4: return direction;
    case 0x8: return pins();
    default:  return 0;   // 0xC / 0x10 are write-only
    }
}

void Gpio::write(uint32_t offset, uint32_t value, AccessSize) {
    const auto v = static_cast<uint16_t>(value);
    switch (offset & 0xff) {
    case 0x0:  output = v; break;
    case 0x4:  direction = v; break;
    case 0xC:  output |= v; break;
    case 0x10: output &= static_cast<uint16_t>(~v); break;
    default: break;
    }
}

// -------------------------------------------------------------- Debug ------
namespace {
constexpr uint64_t kDebugWindow = 50'000;   // 1 ms of 50 MHz clocks
} // namespace

uint32_t Debug::read(uint32_t offset, AccessSize) {
    offset &= 0xffff;
    if (offset >= 0x40 && offset < 0x80) return maxStall[(offset - 0x40) >> 2];
    switch (offset) {
    case 0x00: return 0;            // no watchdog timeout, nothing stalled between instructions
    case 0x04: return 0;
    case 0x08: return 0;
    case 0x0C: return 0;
    case 0x10: return 0;
    case 0x14: return 500'000;
    case 0x18: return 50'000'000;
    case 0x1C: return static_cast<uint32_t>(instructions);
    case 0x20: return static_cast<uint32_t>(instructions >> 32);
    case 0x24: return processorKHz;
    case 0x28: return instrPerMs;
    default:   return 0;
    }
}

void Debug::write(uint32_t offset, uint32_t value, AccessSize) {
    if ((offset & 0xffff) != 0) return;
    if (value & 2) maxStall.fill(0);
    if (value & 4) { instrBase_ = lastTotal_; instructions = 0; windowStartInstr_ = 0; }
}

void Debug::noteStall(unsigned slot, uint32_t cycles) {
    if (slot < maxStall.size()) maxStall[slot] = std::max(maxStall[slot], cycles);
    windowStallCycles_ += cycles;
}

void Debug::tick(uint64_t cycles) {
    windowCycles_ += cycles;
    if (windowCycles_ < kDebugWindow) return;
    const uint64_t instr = instructions - std::min(instructions, windowStartInstr_);
    // Gated clock: the cycles the core was not stalled, scaled to one 1 ms window.
    const uint64_t active = windowCycles_ - std::min(windowCycles_, windowStallCycles_);
    processorKHz = static_cast<uint32_t>(active * kDebugWindow / windowCycles_);   // clocks per ms = kHz
    instrPerMs = static_cast<uint32_t>(instr * kDebugWindow / windowCycles_);
    windowCycles_ = windowStallCycles_ = 0;
    windowStartInstr_ = instructions;
}

void Debug::reset() {
    maxStall.fill(0);
    instrBase_ = lastTotal_;
    instructions = 0;
    processorKHz = instrPerMs = 0;
    windowCycles_ = windowStartInstr_ = windowStallCycles_ = 0;
}

} // namespace labboard
