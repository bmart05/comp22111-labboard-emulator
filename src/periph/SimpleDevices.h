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

// UART (2026 spec). No FIFO: each direction is a single byte register.
//   0x0 TX status R  (1 = ready, 0 = busy sending the last byte)
//   0x4 TX data   R/W (write sends a byte; read returns the last byte written)
//   0x8 RX status R  (1 = a byte is waiting; cleared by reading this register)
//   0xC RX data   R  (the received byte)
// Bytes take one character time at 115200 8N1 (~87 us) in each direction.
// Bytes from the host are queued here and delivered one per character time;
// a byte that arrives before the program reads the previous one overwrites
// it, as on the board, and is counted in `rxOverruns`.
class Uart : public Peripheral {
public:
    static constexpr uint64_t kCharCycles = 50'000'000ull * 10 / 115200;   // start + 8 data + stop
    std::string_view name() const override { return "UART"; }
    uint32_t read(uint32_t offset, AccessSize size) override;
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void tick(uint64_t cycles) override;
    void reset() override;
    void hostSend(uint8_t byte) { incoming.push_back(byte); } // UI / Bennett typed a key
    std::deque<uint8_t> incoming;  // host -> program, waiting to go down the wire
    std::string txLog;             // program -> host, for the UI console (UI trims it)
    std::deque<uint8_t> txFifo;    // program -> host, drained by Bennett's terminal
    uint8_t rxData = 0, txLast = 0;
    bool rxFull = false;
    uint64_t rxOverruns = 0, txDroppedWhileBusy = 0;
private:
    uint64_t txBusy_ = 0, rxWire_ = 0;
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

// Switches / buttons / blue LEDs.
// 0x0: [3:0] SW5-8, [7:4] SW1-4, [9:8] joystick buttons, [13:11] blue LEDs 1-3 mirror.
// 0x4: blue LEDs, bits [2:0] = LED 1..3.
class Switches : public Peripheral {
public:
    explicit Switches(const BoardInputs& in) : in_(in) {}
    std::string_view name() const override { return "Switches"; }
    uint32_t read(uint32_t offset, AccessSize size) override;  // pack inputs into the bit layout above
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void reset() override { blueLeds = 0; }
    uint32_t blueLeds = 0;   // bit i = blue LED i+1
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
// 0x1000 LDR (10-bit, 0..1023), 0x2000 Hall effect (bit0).
// Temperature and LDR reads are I2C transfers, so they stall the CPU.
class Sensors : public Peripheral {
public:
    explicit Sensors(const BoardInputs& in) : in_(in) {}
    std::string_view name() const override { return "Sensors"; }
    uint32_t read(uint32_t offset, AccessSize size) override;   // convert UI values to register encodings
    void write(uint32_t, uint32_t, AccessSize) override {}
private:
    const BoardInputs& in_;
};

// GPIO: 16 pins, bits [7:0] = port A, [15:8] = port B.
//   0x0 output data R/W, 0x4 direction R/W (1 = input, reset all 1),
//   0x8 input data R (live pin values), 0xC set W, 0x10 clear W.
// The UI can drive pins that are inputs (`external`); output pins read back
// what the program drives.
class Gpio : public Peripheral {
public:
    std::string_view name() const override { return "GPIO"; }
    uint32_t read(uint32_t offset, AccessSize size) override;
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void reset() override { output = 0; direction = 0xffff; }
    uint16_t pins() const { return static_cast<uint16_t>((output & ~direction) | (external & direction)); }
    uint16_t output = 0, direction = 0xffff, external = 0;
};

// Debug / stall monitor (2026 spec, section 18). The emulator has no hung
// I2C buses, so the watchdog never fires; the stall and throughput records
// are real.
//   0x00 status, 0x04 timeout mask, 0x08 timeout count, 0x0C last address,
//   0x10 stall now, 0x14 timeout (500000 clocks), 0x18 clock (50 MHz),
//   0x1C/0x20 instructions low/high, 0x24 processor kHz (last 1 ms),
//   0x28 instructions in the last 1 ms, 0x40+4i longest stall on slot i.
class Debug : public Peripheral {
public:
    std::string_view name() const override { return "Debug"; }
    uint32_t read(uint32_t offset, AccessSize size) override;
    void write(uint32_t offset, uint32_t value, AccessSize size) override;
    void tick(uint64_t cycles) override;   // close 1 ms measurement windows
    void reset() override;
    // Fed by the Board / Machine:
    void noteStall(unsigned slot, uint32_t cycles);
    void noteInstructions(uint64_t total) {
        if (total < instrBase_) instrBase_ = 0;   // the CPU's own counter was reset
        lastTotal_ = total;
        instructions = total - instrBase_;
    }
    uint64_t instructions = 0;             // since reset / last clear
    std::array<uint32_t, 16> maxStall{};
    uint32_t processorKHz = 0, instrPerMs = 0;
private:
    uint64_t instrBase_ = 0, lastTotal_ = 0, windowCycles_ = 0, windowStartInstr_ = 0, windowStallCycles_ = 0;
};

} // namespace labboard
