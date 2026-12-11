#pragma once
// Piezo buzzer, audio DAC and the DS1388 RTC.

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
// (0 stop, 1 play, 3 pause), 0xC data (debug round-trip), 0x10 phase, 0x100 table.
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
    // Sample at `cycle` (0..1) through the waveform; the audio output keeps its
    // own phase so that pitch changes (vibrato, slides) don't click.
    float sampleAtPhase(double cycle) const;
    uint32_t period = 400000, amplitude = 16, status = 0, lastSample = 0, phase = 0, dataReg = 0;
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

} // namespace labboard
