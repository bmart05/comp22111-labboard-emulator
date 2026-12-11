#include "Machine.h"

#include "core/Board.h"
#include "periph/SimpleDevices.h"

#include <chrono>

namespace labboard {

namespace {
constexpr uint32_t kEbreak = 0x00100073;
constexpr uint64_t kTouchTickMin = 64;        // min cycles between ticks caused by device accesses
constexpr uint64_t kTickEvery = 256;          // cycles between peripheral ticks when no device is touched
constexpr uint64_t kBatchUnthrottled = 50'000; // instructions per lock when running flat out
} // namespace

Machine::Machine(Board& board, ICpu& cpu) : board_(board), cpu_(cpu) {}

Machine::~Machine() { shutdown(); }

void Machine::start() {
    if (thread_.joinable()) return;
    quit_ = false;
    board_.hostTimeNs = Timer::steadyNowNs();
    for (int i = 0; i < 2; ++i) board_.timer(i).timeSource = &board_.hostTimeNs;
    thread_ = std::thread(&Machine::threadMain, this);
}

void Machine::shutdown() {
    quit_ = true;
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
}

// ---------------------------------------------------------------- control --

void Machine::prepareResume() {
    // Resuming from an ebreak: step over it, otherwise we would stop again
    // immediately. Resuming from a breakpoint: execute that instruction once.
    std::lock_guard lk(board_.mutex());
    const auto st = status_.load();
    if (st == ProcessorStatus::StoppedProgramme) {
        BusResult r = board_.bus().read(cpu_.pc(), AccessSize::Word);
        if (r.ok && r.value == kEbreak) cpu_.setPc(cpu_.pc() + 4);
    }
    skipBreakpointOnce_ = true;
}

void Machine::run() {
    prepareResume();
    stepBudget_ = 0;
    status_ = ProcessorStatus::Running;
    wake_.notify_all();
}

void Machine::step(uint32_t count) {
    if (count == 0) count = 1;
    prepareResume();
    stepBudget_ = count;
    status_ = ProcessorStatus::BusyStepping;
    wake_.notify_all();
    // Bennett expects the step to have happened by the time it asks for
    // registers, so wait (briefly) for the emulation thread to finish it.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (status_.load() == ProcessorStatus::BusyStepping && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::microseconds(50));
}

void Machine::stop() {
    // Taking the board lock means the emulation thread is between batches,
    // so once we return nothing else executes.
    std::lock_guard lk(board_.mutex());
    stepBudget_ = 0;
    const auto st = status_.load();
    if (st == ProcessorStatus::Running || st == ProcessorStatus::BusyStepping)
        status_ = ProcessorStatus::StoppedUser;
}

void Machine::resetCpu() {
    std::lock_guard lk(board_.mutex());
    stepBudget_ = 0;
    cpu_.reset(0);
    board_.reset(/*clearRam=*/false);   // Bennett downloads the program again anyway
    steps_ = 0;
    cycles_ = 0;
    pendingTicks_ = 0;
    skipBreakpointOnce_ = false;
    status_ = ProcessorStatus::Reset;
}

void Machine::clearRam() {
    std::lock_guard lk(board_.mutex());
    board_.ram().clear();
}

LoadResult Machine::loadProgramFile(const std::string& path) {
    std::lock_guard lk(board_.mutex());   // the emulation thread is between batches
    stepBudget_ = 0;
    cpu_.reset(0);
    board_.reset(/*clearRam=*/true);      // nothing left over from the last program
    steps_ = 0;
    cycles_ = 0;
    pendingTicks_ = 0;
    skipBreakpointOnce_ = false;
    status_ = ProcessorStatus::Reset;
    return loadProgram(board_, path);
}

void Machine::resetPeripherals() {
    std::lock_guard lk(board_.mutex());
    board_.reset(false);
}

// --------------------------------------------------------- debugger access --

uint32_t Machine::readMemory(uint32_t address, AccessSizeBytes size) {
    std::lock_guard lk(board_.mutex());
    BusResult r = board_.bus().read(address, static_cast<AccessSize>(size));
    return r.ok ? r.value : 0;
}

void Machine::writeMemory(uint32_t address, uint32_t value, AccessSizeBytes size) {
    std::lock_guard lk(board_.mutex());
    board_.bus().write(address, value, static_cast<AccessSize>(size));
}

uint32_t Machine::readRegister(unsigned index) {
    std::lock_guard lk(board_.mutex());
    if (index == 32) return cpu_.pc();
    return index < 32 ? cpu_.reg(index) : 0;
}

void Machine::writeRegister(unsigned index, uint32_t value) {
    std::lock_guard lk(board_.mutex());
    if (index == 32) cpu_.setPc(value);
    else if (index < 32) cpu_.setReg(index, value);
}

uint32_t Machine::readCsr(uint16_t number) {
    std::lock_guard lk(board_.mutex());
    return cpu_.csr(number);
}

void Machine::writeCsr(uint16_t number, uint32_t value) {
    std::lock_guard lk(board_.mutex());
    cpu_.setCsr(number, value);
}

std::vector<uint8_t> Machine::drainUartOutput() {
    std::lock_guard lk(board_.mutex());
    auto& fifo = board_.uart().txFifo;
    std::vector<uint8_t> out(fifo.begin(), fifo.end());
    fifo.clear();
    return out;
}

void Machine::sendUartInput(uint8_t byte) {
    std::lock_guard lk(board_.mutex());
    board_.uart().hostSend(byte);
}

void Machine::setBreakpoint(unsigned id, uint32_t address) {
    if (id >= bps_.size()) return;
    std::lock_guard lk(board_.mutex());
    bps_[id].address = address;
}

Breakpoint Machine::breakpoint(unsigned id) const {
    return id < bps_.size() ? bps_[id] : Breakpoint{};
}

bool Machine::hitBreakpoint(uint32_t pc) const {
    for (const auto& bp : bps_)
        if (bp.active() && bp.address == pc) return true;
    return false;
}

// ------------------------------------------------------------ the thread ---

void Machine::flushTicks() {
    if (pendingTicks_) {
        board_.debug().noteInstructions(steps_);
        board_.tick(pendingTicks_);
        pendingTicks_ = 0;
    }
}

void Machine::threadMain() {
    using clock = std::chrono::steady_clock;
    auto epoch = clock::now();
    uint64_t epochCycles = 0;
    bool wasRunning = false;

    while (!quit_) {
        const auto st = status_.load();
        const bool active = st == ProcessorStatus::Running || st == ProcessorStatus::BusyStepping;
        if (!active) {
            // Peripherals keep running while the CPU is halted (buzzer notes
            // finish, the LED flush completes), in real time.
            {
                std::lock_guard lk(board_.mutex());
                board_.hostTimeNs = Timer::steadyNowNs();
                flushTicks();
                board_.tick(kClockHz / 1000);
            }
            wasRunning = false;
            std::unique_lock lk(wakeMutex_);
            wake_.wait_for(lk, std::chrono::milliseconds(1));
            continue;
        }
        if (!wasRunning) { epoch = clock::now(); epochCycles = cycles_; wasRunning = true; }

        const uint64_t hz = speedHz_.load();
        const uint64_t batch = hz ? std::max<uint64_t>(1, hz / 2000 / cyclesPerInstruction_) : kBatchUnthrottled;
        {
            std::lock_guard lk(board_.mutex());
            const auto batchStart = clock::now();
            board_.hostTimeNs = Timer::steadyNowNs();
            for (uint64_t i = 0; i < batch; ++i) {
                if ((i & 1023) == 1023) {
                    const auto t = clock::now();
                    board_.hostTimeNs = static_cast<uint64_t>(
                        std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count());
                    // Never hold the board for more than ~2 ms: the UI and Bennett need it too.
                    if (t - batchStart > std::chrono::milliseconds(2)) break;
                }
                const auto now = status_.load();
                if (now != ProcessorStatus::Running && now != ProcessorStatus::BusyStepping) break;

                if (!skipBreakpointOnce_ && hitBreakpoint(cpu_.pc())) {
                    status_ = ProcessorStatus::StoppedBreakpoint;
                    stepBudget_ = 0;
                    break;
                }
                skipBreakpointOnce_ = false;

                const StepResult r = cpu_.step();
                const uint64_t c = uint64_t(r.cycles) * cyclesPerInstruction_;
                cycles_ += c;
                pendingTicks_ += c;
                // Bring devices up to date before the program can see them, but not on
                // every access of a tight polling loop (that halves the emulated speed):
                // a status bit that changes up to kTouchTickMin cycles late is invisible.
                if (pendingTicks_ >= kTickEvery || (pendingTicks_ >= kTouchTickMin && board_.bus().takePeripheralTouched()))
                    flushTicks();

                if (r.event == StepEvent::None) ++steps_;
                switch (r.event) {
                case StepEvent::Ebreak: status_ = ProcessorStatus::StoppedProgramme; break;
                case StepEvent::Ecall: status_ = ProcessorStatus::HandlingEcall; break;
                case StepEvent::Fault: status_ = ProcessorStatus::StoppedHardware; break;
                case StepEvent::None: break;
                }
                if (r.event != StepEvent::None) { stepBudget_ = 0; break; }

                if (status_.load() == ProcessorStatus::BusyStepping) {
                    if (--stepBudget_ == 0) { status_ = ProcessorStatus::StoppedUser; break; }
                }
            }
            flushTicks();
        }

        // Throttle: sleep until wall-clock time catches up with emulated time.
        bool slept = false;
        if (hz) {
            const double emulated = double(cycles_ - epochCycles) / double(hz);
            const double real = std::chrono::duration<double>(clock::now() - epoch).count();
            if (emulated > real) {
                std::this_thread::sleep_for(std::chrono::duration<double>(emulated - real));
                slept = true;
            } else if (real - emulated > 0.25) {
                // Too far behind (debugger traffic, slow machine): don't try
                // to catch up in a burst, just carry on from now.
                epoch = clock::now();
                epochCycles = cycles_;
            }
        }
        // std::mutex is not fair: if another thread is waiting for the board,
        // step aside until it has had it, otherwise carry straight on (a fixed
        // sleep here cost ~20% of the emulated speed).
        if (!slept) {
            for (int spins = 0; board_.mutex().contended() && spins < 2000; ++spins) std::this_thread::yield();
        }
    }
}

} // namespace labboard
