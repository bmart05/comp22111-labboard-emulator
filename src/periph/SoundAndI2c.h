#pragma once
// Piezo buzzer, audio DAC, DS1388 RTC and the two generic I2C controllers.

#include "core/Peripheral.h"

#include <array>
#include <atomic>
#include <ctime>
#include <deque>
#include <map>

namespace labboard {

// Piezo buzzer: 0x0 note (1..85 = C2..C9, 0 stops), 0x4 duration ms,
// 0x8 control (bit0 on; clears itself when the duration runs out).
class Buzzer : public Peripheral {
public:
    std::string_view name() const override { return "Buzzer"; }
    uint32_t read(uint32_t offset, AccessSize size) override;
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void tick(uint64_t cycles) override;  // count down the duration
    void reset() override;
    static double noteToHz(uint32_t note);  // note 1 = C2 (65.41 Hz), equal temperament
    uint32_t note = 0, durationMs = 0;
    bool playing = false;
private:
    uint64_t cyclesLeft_ = 0;
};

// Audio output / DAC: plays a 32-sample, 12-bit waveform table.
// 0x0 period (ns per whole waveform), 0x4 amplitude, 0x8 status
// (0 stop, 1 play, 3 pause), 0xC last sample, 0x10 phase, 0x100 table.
class AudioDac : public Peripheral {
public:
    AudioDac();
    std::string_view name() const override { return "Audio"; }
    uint32_t read(uint32_t offset, AccessSize size) override;
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void tick(uint64_t cycles) override;  // advance phase in emulated time
    void reset() override;
    // Called by the host audio callback: sample value in [-1, 1] at time t.
    float sampleAt(double seconds) const;
    uint32_t period = 400000, amplitude = 16, status = 0, lastSample = 0, phase = 0;
    std::array<uint16_t, 32> table{};
private:
    uint64_t phaseCycles_ = 0;
};

// DS1388 real time clock behind I2C. Registers are BCD, seeded from host
// local time, and keep ticking in emulated time.
// 0x0 status (bit31 write pending), 0x4.. 0x34 RTC registers 0x00..0x0C.
class Rtc : public Peripheral {
public:
    Rtc();
    std::string_view name() const override { return "RTC"; }
    uint32_t read(uint32_t offset, AccessSize size) override;
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void tick(uint64_t cycles) override;  // advance hundredths; finish pending write
    void reset() override;
    std::array<uint8_t, 13> regs{};
private:
    void loadHostTime();          // fill regs from the PC's clock
    void advanceHundredth();      // BCD increment with carry through seconds..year
    uint64_t subCycles_ = 0;
    uint64_t writePending_ = 0;
};

// Generic I2C controller (0x150000 / 0x160000). A small bus model with
// "devices" that answer register reads/writes, so programs that talk to
// the LED matrix, RTC, etc. directly over I2C still get sensible replies.
// 0x0 status, 0x4 reg addr, 0x8 device addr, 0xC read count,
// 0x10 bytes available, 0x14 data FIFO, 0x18 FIFO size.
class I2cController : public Peripheral {
public:
    explicit I2cController(const char* name) : name_(name) {}
    std::string_view name() const override { return name_; }
    uint32_t read(uint32_t offset, AccessSize size) override;
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void tick(uint64_t cycles) override;  // complete the transaction, fill the RX FIFO
    void reset() override;
private:
    const char* name_;
    uint32_t status_ = 0, regAddr_ = 0, devAddr_ = 0, readCount_ = 0;
    std::deque<uint8_t> rx_, tx_;
    std::map<uint16_t, uint8_t> scratch_;  // fake register file per (device, reg)
    uint64_t busy_ = 0;
};

} // namespace labboard
