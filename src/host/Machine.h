#pragma once
// Run control: owns the emulation thread and plays the role of the
// MicroBlaze "SubSystem" on the real board (run / step / stop / reset /
// breakpoints / status). Both the Bennett protocol server and the UI's
// buttons talk to the CPU only through this class.

#include "BennettProtocol.h"
#include "cpu/ICpu.h"
#include "host/ProgramLoader.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

namespace labboard {

class Board;

struct Breakpoint {
    uint32_t address = 1;   // bit0 set = disabled (same encoding as the firmware)
    bool active() const { return (address & 1) == 0; }
};

class Machine {
public:
    static constexpr int kBreakpoints = 4;

    Machine(Board& board, ICpu& cpu);
    ICpu& cpu() { return cpu_; }   // for settings such as the course ISA check
    ~Machine();                         // stops the thread

    void start();                       // spawn the emulation thread
    void shutdown();                    // join it

    // ---- run control (thread-safe) ------------------------------------------
    void run();                         // free-run until breakpoint/ebreak/stop
    void step(uint32_t count = 1);      // execute `count` instructions then stop
    void stop();                        // user stop ("Stopped (User)")
    void resetCpu();                    // PC=0, regs cleared, peripherals reset, RAM kept (Bennett reloads it)
    void resetPeripherals();            // peripherals only (Bennett "Reset Periph")
    void clearRam();                    // zero all 64 KiB of RAM (UI button; Bennett never does this)
    // Stop, reset the CPU and peripherals, clear RAM and load a .kmd / .bin
    // (the UI's Open / Reload). The caller runs it if it wants to.
    LoadResult loadProgramFile(const std::string& path);
    ProcessorStatus status() const { return status_.load(); }
    uint64_t stepsSinceReset() const { return steps_.load(); }

    // ---- debugger access (thread-safe, used by Bennett + UI) ----------------
    uint32_t readMemory(uint32_t address, AccessSizeBytes size);
    void writeMemory(uint32_t address, uint32_t value, AccessSizeBytes size);
    uint32_t readRegister(unsigned index);          // 0..31 = x0..x31, 32 = PC
    void writeRegister(unsigned index, uint32_t value);
    uint32_t readCsr(uint16_t number);
    void writeCsr(uint16_t number, uint32_t value);

    // Bennett's terminal window: program UART output / keyboard input.
    std::vector<uint8_t> drainUartOutput();
    void sendUartInput(uint8_t byte);

    void setBreakpoint(unsigned id, uint32_t address);
    Breakpoint breakpoint(unsigned id) const;

    // Emulated clock speed. 0 = as fast as possible.
    void setSpeedHz(uint64_t hz) { speedHz_ = hz; }
    uint64_t speedHz() const { return speedHz_; }

    // Clock cycles per instruction. The board's core is your own design, so
    // this is a knob: raise it if delay loops run faster than on the board.
    void setCyclesPerInstruction(uint32_t cpi) { cyclesPerInstruction_ = cpi ? cpi : 1; }
    uint32_t cyclesPerInstruction() const { return cyclesPerInstruction_; }

    uint64_t cycles() const { return cycles_.load(); }

private:
    void threadMain();                  // batches of instructions, throttled to speedHz_
    void prepareResume();               // step over ebreak / current breakpoint before running
    void flushTicks();                  // give peripherals the cycles executed so far
    bool hitBreakpoint(uint32_t pc) const;

    Board& board_;
    ICpu& cpu_;
    std::thread thread_;
    std::mutex wakeMutex_;
    std::condition_variable wake_;
    std::atomic<bool> quit_{false};
    std::atomic<ProcessorStatus> status_{ProcessorStatus::Reset};
    std::atomic<uint64_t> steps_{0};
    std::atomic<uint64_t> stepBudget_{0};    // >0 while stepping
    std::atomic<uint64_t> speedHz_{50'000'000};
    std::atomic<uint32_t> cyclesPerInstruction_{1};
    std::atomic<uint64_t> cycles_{0};
    uint64_t pendingTicks_ = 0;
    std::array<Breakpoint, kBreakpoints> bps_{};
    bool skipBreakpointOnce_ = false;         // so "run" from a breakpoint makes progress
};

} // namespace labboard
