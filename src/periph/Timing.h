#pragma once
// How long the slow serial buses take, in 50 MHz system-clock cycles.
// These are estimates (400 kHz I2C, 12.5 MHz SPI); what matters is that
// operations take *some* time so status polling behaves like the board.

#include <cstdint>

namespace labboard::timing {

constexpr uint64_t kI2cByte = 50'000'000 / 400'000 * 9;   // 9 bit-times per byte incl. ACK = 1125
constexpr uint64_t kSpiByte = 8 * 4;                       // 8 bits, 4 cycles per bit = 32

constexpr uint64_t i2cTransfer(uint64_t bytes) { return (bytes + 1) * kI2cByte; }  // +1 address byte
constexpr uint64_t spiTransfer(uint64_t bytes) { return bytes * kSpiByte; }

constexpr uint64_t kMillisecond = 50'000;

} // namespace labboard::timing
