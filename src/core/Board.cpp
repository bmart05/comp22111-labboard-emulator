#include "Board.h"

#include "periph/DisplayDevices.h"
#include "periph/SimpleDevices.h"
#include "periph/SoundAndI2c.h"

namespace labboard {

namespace {
constexpr uint32_t kWindow = 0x10000;      // every peripheral gets 64 KiB
constexpr uint32_t kBigWindow = 0x100000;  // RAM and LCD get 1 MiB
} // namespace

Board::Board() {
    ram_ = std::make_unique<Ram>();
    timers_[0] = std::make_unique<Timer>("Timer 0");
    timers_[1] = std::make_unique<Timer>("Timer 1");
    uart_ = std::make_unique<Uart>();
    ledMatrix_ = std::make_unique<LedMatrix>();
    touch_ = std::make_unique<LcdTouch>(inputs_);
    gpio_ = std::make_unique<Gpio>();
    debug_ = std::make_unique<Debug>();
    haptic_ = std::make_unique<Haptic>();
    switches_ = std::make_unique<Switches>(inputs_);
    rtc_ = std::make_unique<Rtc>();
    audio_ = std::make_unique<AudioDac>();
    joystick_ = std::make_unique<Joystick>(inputs_);
    buzzer_ = std::make_unique<Buzzer>();
    sensors_ = std::make_unique<Sensors>(inputs_);
    lcd_ = std::make_unique<Lcd>();

    bus_.attach(*ram_, addr::Ram, kBigWindow, /*byteAddressable=*/true);
    bus_.attach(*timers_[0], addr::Timer0, kWindow);
    bus_.attach(*timers_[1], addr::Timer1, kWindow);
    bus_.attach(*uart_, addr::Uart, kWindow);
    bus_.attach(*ledMatrix_, addr::LedMatrix, kWindow);
    bus_.attach(*touch_, addr::Touch, kWindow);
    bus_.attach(*gpio_, addr::Gpio, kWindow);
    bus_.attach(*debug_, addr::Debug, kWindow);
    bus_.attach(*haptic_, addr::Haptic, kWindow);
    bus_.attach(*switches_, addr::Switches, kWindow);
    bus_.attach(*rtc_, addr::Rtc, kWindow);
    bus_.attach(*audio_, addr::Audio, kWindow);
    bus_.attach(*joystick_, addr::Joystick, kWindow);
    bus_.attach(*buzzer_, addr::Buzzer, kWindow);
    bus_.attach(*sensors_, addr::Sensors, kWindow);
    bus_.attach(*lcd_, addr::Lcd, kBigWindow);

    bus_.reset();
}

Board::~Board() = default;

void Board::noteStall(uint32_t address, uint32_t cycles) {
    // Slot numbers are the memory-map indices: 0 RAM, 1..7 = 0x10_0000..0x16_0000,
    // 8 LCD, 9..15 = 0x18_0000..0x1E_0000.
    address &= 0x01FF'FFFF;
    unsigned slot = 0;
    if (address >= addr::Lcd) slot = 8;
    else if (address >= 0x100000) slot = ((address - 0x100000) >> 16) + 1;
    debug_->noteStall(slot, cycles);
}

void Board::tick(uint64_t cycles) { bus_.tick(cycles); }

void Board::reset(bool clearRam) {
    bus_.reset();           // Ram::reset() is a no-op, so memory survives
    if (clearRam) ram_->clear();
    undecodedCount = 0;
    lastUndecoded = 0;
}

} // namespace labboard
