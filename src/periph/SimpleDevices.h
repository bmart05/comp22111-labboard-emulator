#pragma once
// The small, register-only devices: RAM, timers, UART, haptic motor,
// switches / blue LED, joystick ADC and sensors.
// Register maps follow docs/LabBoardPeriph (and the Verilog where the doc is
// silent). Each class keeps its registers as plain members so the UI can read
// them directly while holding Board::mutex().

#include "core/Peripheral.h"
#include "core/BoardIo.h"

#include <array>
#include <atomic>
#include <deque>
#include <string>
#include <vector>

namespace labboard {

// 64 KiB of main memory, repeated (aliased) across the 1 MiB RAM window, as
// the board only decodes the low 16 address bits inside it.
class Ram : public Peripheral {
public:
    static constexpr uint32_t kSize = 64 * 1024;
    std::string_view name() const override { return "RAM"; }
    uint32_t read(uint32_t offset, AccessSize size) override;          // little-endian byte/half/word load
    void write(uint32_t offset, uint32_t value, AccessSize size) override; // byte-lane store
    void clear();                                                      // zero all memory (Bennett reset)
    const uint8_t* data() const { return mem_.data(); }                // for the memory viewer
    uint8_t* bytes() { return mem_.data(); }                           // CPU fast path
private:
    std::array<uint8_t, kSize> mem_{};
};

// Timer 0 / Timer 1, as in the 2026 Lab Board Peripheral Reference:
//   0x0 Counter R/W  current count. Writing any non-zero value starts a
//                    countdown from that value; it stops at 0.
//   0x4 Control R    countdown frequency in Hz (fixed).
// The countdown runs on the host's wall clock (steady_clock), not on emulated
// CPU cycles, so delays last the same real time whatever the CPU speed, CPI or
// debugger state (the real timer keeps counting while the CPU is halted).
class Timer : public Peripheral {
public:
    static constexpr uint32_t kDefaultFrequencyHz = 1'000'000;
    using Clock = uint64_t (*)();                  // nanoseconds, monotonic
    static uint64_t steadyNowNs();

    explicit Timer(std::string name) : name_(std::move(name)) {}
    std::string_view name() const override { return name_; }
    uint32_t read(uint32_t offset, AccessSize size) override;
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void reset() override { loaded_ = 0; }

    uint32_t counter() const;                      // current count, computed from the clock
    bool running() const { return counter() != 0; }
    uint32_t frequencyHz = kDefaultFrequencyHz;    // what 0x4 reports
    Clock clock = &steadyNowNs;                    // tests swap in a fake clock
    // When set, the time is read from here instead of calling `clock`. The
    // Machine keeps it current (every ~1000 instructions), because reading the
    // host clock on every poll is slow on some PCs (HPET: ~1.3 us a call).
    const std::atomic<uint64_t>* timeSource = nullptr;
private:
    uint64_t now() const { return timeSource ? timeSource->load(std::memory_order_relaxed) : clock(); }
    std::string name_;
    uint32_t loaded_ = 0;                          // value written to 0x0
    uint64_t startNs_ = 0;                         // when it was written
};

// UART: bytes to/from the terminal. Output goes both to the board window's
// console and to Bennett's terminal (which polls it over the protocol).
// 0x0 RX status (1 = byte waiting), 0x4 TX status (0 = ready),
// 0x8 RX data (pops), 0xC TX data (pushes to the terminal).
class Uart : public Peripheral {
public:
    std::string_view name() const override { return "UART"; }
    uint32_t read(uint32_t offset, AccessSize size) override;
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void reset() override;
    void hostSend(uint8_t byte) { rx.push_back(byte); } // UI / Bennett typed a key
    std::deque<uint8_t> rx;        // host -> program
    std::string txLog;             // program -> host, for the UI console (UI trims it)
    std::deque<uint8_t> txFifo;    // program -> host, drained by Bennett's terminal
};

// Haptic motor: 0x0 on/off. 0x4 reads 0xf00d (ID value from the Verilog).
class Haptic : public Peripheral {
public:
    std::string_view name() const override { return "Haptic"; }
    uint32_t read(uint32_t offset, AccessSize size) override;
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void reset() override { on = false; }
    bool on = false;
};

// Switches / buttons / blue LED.
// 0x0: [3:0] SW5-8, [7:4] SW1-4, [9:8] joystick buttons, [11] blue LED mirror.
// 0x4: blue LED (bit0).
class Switches : public Peripheral {
public:
    explicit Switches(const BoardInputs& in) : in_(in) {}
    std::string_view name() const override { return "Switches"; }
    uint32_t read(uint32_t offset, AccessSize size) override;  // pack inputs into the bit layout above
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void reset() override { blueLed = false; }
    bool blueLed = false;
private:
    const BoardInputs& in_;
};

// Joystick ADC: 0x0 X1, 0x4 Y1, 0x8 X2, 0xC Y2 (0..0x7fff).
class Joystick : public Peripheral {
public:
    explicit Joystick(const BoardInputs& in) : in_(in) {}
    std::string_view name() const override { return "Joystick"; }
    uint32_t read(uint32_t offset, AccessSize size) override;
    void write(uint32_t, uint32_t, AccessSize) override {}
private:
    const BoardInputs& in_;
};

// Sensors: 0x0000 temperature (11-bit two's complement, 0.125 C/LSB),
// 0x1000 LDR (14-bit), 0x2000 Hall effect (bit0).
class Sensors : public Peripheral {
public:
    explicit Sensors(const BoardInputs& in) : in_(in) {}
    std::string_view name() const override { return "Sensors"; }
    uint32_t read(uint32_t offset, AccessSize size) override;   // convert UI values to register encodings
    void write(uint32_t, uint32_t, AccessSize) override {}
private:
    const BoardInputs& in_;
};

} // namespace labboard
