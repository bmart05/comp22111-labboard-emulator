// C API (include/labboard/labboard.h): lets another emulator use the board
// and its window without the built-in CPU.

#include "labboard/labboard.h"

#include "core/Board.h"
#include "ui/App.h"

#include <memory>
#include <thread>

struct lb_board {
    labboard::Board board;
    labboard::AppStatus status;
    std::thread gui;
};

extern "C" {

lb_board* lb_create(void) { return new lb_board(); }

void lb_destroy(lb_board* b) {
    if (!b) return;
    lb_gui_stop(b);
    delete b;
}

bool lb_read(lb_board* b, uint32_t address, unsigned size, uint32_t* value) {
    std::lock_guard lk(b->board.mutex());
    const auto r = b->board.read(address, static_cast<labboard::AccessSize>(size));
    if (value) *value = r.value;
    return r.ok;
}

bool lb_write(lb_board* b, uint32_t address, unsigned size, uint32_t value) {
    std::lock_guard lk(b->board.mutex());
    return b->board.write(address, value, static_cast<labboard::AccessSize>(size));
}

void lb_tick(lb_board* b, uint64_t cycles) {
    std::lock_guard lk(b->board.mutex());
    b->board.tick(cycles);
}

void lb_reset(lb_board* b, bool clear_ram) {
    std::lock_guard lk(b->board.mutex());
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
