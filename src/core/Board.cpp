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
    i2c_[0] = std::make_unique<I2cController>("I2C 2");
    i2c_[1] = std::make_unique<I2cController>("I2C 3 (HS)");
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
    bus_.attach(*i2c_[0], addr::I2c2, kWindow);
    bus_.attach(*i2c_[1], addr::I2c3, kWindow);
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

void Board::tick(uint64_t cycles) { bus_.tick(cycles); }

void Board::reset(bool clearRam) {
    bus_.reset();           // Ram::reset() is a no-op, so memory survives
    if (clearRam) ram_->clear();
    undecodedCount = 0;
    lastUndecoded = 0;
}

} // namespace labboard
