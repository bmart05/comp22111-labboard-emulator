// C API (include/labboard/labboard.h): lets another emulator use the board
// and its window without the built-in CPU.

#include "labboard/labboard.h"

#include "core/Board.h"
#include "periph/SimpleDevices.h"
#include "ui/App.h"

#include <cstdlib>
#include <memory>
#include <thread>

struct lb_board {
    labboard::Board board;
    labboard::AppStatus status;
    std::thread gui;
    uint64_t stall = 0;        // guarded by board.mutex()
    uint64_t sinceClock = 0;   // cycles ticked since hostTimeNs was refreshed
};

namespace {
// Set while this thread holds the board between lb_begin and lb_end, so the
// calls in between skip locking.
thread_local lb_board* tlsHeld = nullptr;

struct Guard {
    lb_board* b;
    bool locked;
    explicit Guard(lb_board* board) : b(board), locked(tlsHeld != board) { if (locked) b->board.mutex().lock(); }
    ~Guard() { if (locked) b->board.mutex().unlock(); }
};
} // namespace

extern "C" {

// Reading the host clock can cost over a microsecond (HPET), and programs
// poll the timers in tight loops, so the timers read a cached copy that
// lb_tick refreshes about every 20 us of board time.
constexpr uint64_t kClockRefreshCycles = 1000;

lb_board* lb_create(void) {
    auto* b = new lb_board();
    b->board.hostTimeNs = labboard::Timer::steadyNowNs();
    for (int i = 0; i < 2; ++i) b->board.timer(i).timeSource = &b->board.hostTimeNs;
    return b;
}

void lb_destroy(lb_board* b) {
    if (!b) return;
    lb_gui_stop(b);
    delete b;
}

bool lb_read(lb_board* b, uint32_t address, unsigned size, uint32_t* value) {
    Guard g(b);
    const auto r = b->board.read(address, static_cast<labboard::AccessSize>(size));
    b->stall += r.stall;
    if (value) *value = r.value;
    return r.ok;
}

bool lb_write(lb_board* b, uint32_t address, unsigned size, uint32_t value) {
    Guard g(b);
    uint32_t stall = 0;
    const bool ok = b->board.write(address, value, static_cast<labboard::AccessSize>(size), &stall);
    b->stall += stall;
    return ok;
}

void lb_begin(lb_board* b) {
    b->board.mutex().lock();
    tlsHeld = b;
}

void lb_end(lb_board* b) {
    if (tlsHeld != b) return;
    tlsHeld = nullptr;
    b->board.mutex().unlock();
}

uint8_t* lb_ram(lb_board* b) { return b->board.ram().bytes(); }

uint64_t lb_take_stall(lb_board* b) {
    Guard g(b);
    const uint64_t s = b->stall;
    b->stall = 0;
    return s;
}

void lb_instructions(lb_board* b, uint64_t total) {
    Guard g(b);
    b->board.debug().noteInstructions(total);
}

size_t lb_uart_read(lb_board* b, uint8_t* buf, size_t max) {
    Guard g(b);
    auto& fifo = b->board.uart().txFifo;
    size_t n = 0;
    while (n < max && !fifo.empty()) { buf[n++] = fifo.front(); fifo.pop_front(); }
    return n;
}

void lb_uart_send(lb_board* b, uint8_t byte) {
    Guard g(b);
    b->board.uart().hostSend(byte);
}

void lb_tick(lb_board* b, uint64_t cycles) {
    Guard g(b);
    b->board.tick(cycles);
    b->sinceClock += cycles;
    if (b->sinceClock >= kClockRefreshCycles) {
        b->sinceClock = 0;
        b->board.hostTimeNs = labboard::Timer::steadyNowNs();
    }
}

void lb_reset(lb_board* b, bool clear_ram) {
    Guard g(b);
    b->board.reset(clear_ram);
}

bool lb_gui_start(lb_board* b) {
    if (b->gui.joinable()) return true;
    b->status.quitRequested = false;
    b->gui = std::thread([b] {
        labboard::App app(b->board, nullptr, b->status);
        {
            std::lock_guard lk(b->status.mutex);
            b->status.link = "driven by an external emulator";
        }
        // LABBOARD_SCREENSHOT=file.bmp saves the window after 2 s (for tests).
        if (const char* shot = std::getenv("LABBOARD_SCREENSHOT")) app.screenshotTo(shot, 2.0);
        if (app.init("ACS Lab Board (external CPU)")) app.run();
        b->status.quitRequested = true;
    });
    return true;
}

void lb_gui_stop(lb_board* b) {
    b->status.quitRequested = true;
    if (b->gui.joinable()) b->gui.join();
}

bool lb_gui_closed(lb_board* b) { return b->status.quitRequested; }

} // extern "C"
