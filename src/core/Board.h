#pragma once
// The whole lab board minus the CPU: RAM + every peripheral, wired onto a Bus
// at the addresses from the LabBoardPeriph reference.
//
// This is the main "plain C++ interface" for plugging in another emulator:
// construct a Board, call read()/write() for every load/store your CPU makes,
// and call tick() as time passes. Nothing here knows about Bennett or the UI.

#include "Bus.h"
#include "BoardIo.h"

#include <atomic>
#include <memory>
#include <mutex>

namespace labboard {

// The board lock. Same as std::mutex, plus a count of threads waiting for it,
// so the emulation thread can hand the board over the moment the UI or Bennett
// wants it, and otherwise keep running without pausing between batches.
class BoardMutex {
public:
    void lock() { waiting_.fetch_add(1, std::memory_order_relaxed); m_.lock(); waiting_.fetch_sub(1, std::memory_order_relaxed); }
    void unlock() { m_.unlock(); }
    bool try_lock() { return m_.try_lock(); }
    bool contended() const { return waiting_.load(std::memory_order_relaxed) > 0; }
private:
    std::mutex m_;
    std::atomic<int> waiting_{0};
};

class Ram;
class Timer;
class Uart;
class LedMatrix;
class LcdTouch;
class Gpio;
class Debug;
class Haptic;
class Switches;
class Rtc;
class AudioDac;
class Joystick;
class Buzzer;
class Sensors;
class Lcd;

namespace addr {
constexpr uint32_t Ram       = 0x000000;
constexpr uint32_t Timer0    = 0x100000;
constexpr uint32_t Timer1    = 0x110000;
constexpr uint32_t Uart      = 0x120000;
constexpr uint32_t LedMatrix = 0x130000;
constexpr uint32_t Touch     = 0x140000;
constexpr uint32_t Gpio      = 0x150000;
constexpr uint32_t Debug     = 0x160000;   // debug / stall monitor
constexpr uint32_t Haptic    = 0x180000;
constexpr uint32_t Switches  = 0x190000;
constexpr uint32_t Rtc       = 0x1A0000;
constexpr uint32_t Audio     = 0x1B0000;
constexpr uint32_t Joystick  = 0x1C0000;
constexpr uint32_t Buzzer    = 0x1D0000;
constexpr uint32_t Sensors   = 0x1E0000;
constexpr uint32_t Lcd       = 0x200000;
} // namespace addr

constexpr uint64_t kClockHz = 50'000'000;   // system clock on the FPGA

class Board {
public:
    Board();
    ~Board();

    // ---- bus access (what a CPU calls) -------------------------------------
    BusResult read(uint32_t address, AccessSize size) {
        BusResult r = bus_.read(address, size);
        if (!r.ok) noteUndecoded(address);
        else if (r.stall) noteStall(address, r.stall);
        return r;
    }
    bool write(uint32_t address, uint32_t value, AccessSize size, uint32_t* stall = nullptr) {
        const bool ok = bus_.write(address, value, size, stall);
        if (!ok) noteUndecoded(address);
        else if (stall && *stall) noteStall(address, *stall);
        return ok;
    }
    // Accesses that no chip select decodes (e.g. the EMPTY slot at 0x170000).
    // The board has no bus error: such stores are dropped and loads read 0,
    // so the CPU carries on. These record it for the UI.
    // Host wall-clock time in ns, kept current by the Machine; the timers
    // read it (see Timer::timeSource).
    std::atomic<uint64_t> hostTimeNs{0};
    uint64_t undecodedCount = 0;
    uint32_t lastUndecoded = 0;
    void noteUndecoded(uint32_t address) { ++undecodedCount; lastUndecoded = address; }
    void noteStall(uint32_t address, uint32_t cycles);   // feeds the Debug peripheral's stall records

    // Advance all devices by `cycles` system-clock cycles.
    void tick(uint64_t cycles);

    // Power-on reset of every peripheral. `clearRam` also zeroes memory.
    void reset(bool clearRam);

    // ---- host side (UI / tests) ---------------------------------------------
    BoardInputs& inputs() { return inputs_; }

    // One lock for the whole board. The emulation thread holds it while it
    // executes a batch of instructions; the UI holds it while it copies state.
    BoardMutex& mutex() { return mutex_; }

    Bus& bus() { return bus_; }

    // Typed access to each device so the UI can draw it.
    Ram& ram() { return *ram_; }
    Timer& timer(int i) { return *timers_[i]; }
    Uart& uart() { return *uart_; }
    LedMatrix& ledMatrix() { return *ledMatrix_; }
    LcdTouch& touch() { return *touch_; }
    Gpio& gpio() { return *gpio_; }
    Debug& debug() { return *debug_; }
    Haptic& haptic() { return *haptic_; }
    Switches& switches() { return *switches_; }
    Rtc& rtc() { return *rtc_; }
    AudioDac& audio() { return *audio_; }
    Joystick& joystick() { return *joystick_; }
    Buzzer& buzzer() { return *buzzer_; }
    Sensors& sensors() { return *sensors_; }
    Lcd& lcd() { return *lcd_; }

private:
    BoardMutex mutex_;
    BoardInputs inputs_;
    Bus bus_;

    std::unique_ptr<Ram> ram_;
    std::unique_ptr<Timer> timers_[2];
    std::unique_ptr<Uart> uart_;
    std::unique_ptr<LedMatrix> ledMatrix_;
    std::unique_ptr<LcdTouch> touch_;
    std::unique_ptr<Gpio> gpio_;
    std::unique_ptr<Debug> debug_;
    std::unique_ptr<Haptic> haptic_;
    std::unique_ptr<Switches> switches_;
    std::unique_ptr<Rtc> rtc_;
    std::unique_ptr<AudioDac> audio_;
    std::unique_ptr<Joystick> joystick_;
    std::unique_ptr<Buzzer> buzzer_;
    std::unique_ptr<Sensors> sensors_;
    std::unique_ptr<Lcd> lcd_;
};

} // namespace labboard
