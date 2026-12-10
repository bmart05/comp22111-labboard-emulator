#include "Test.h"

#include "core/Board.h"
#include "periph/DisplayDevices.h"
#include "periph/SimpleDevices.h"
#include "periph/SoundAndI2c.h"

using namespace labboard;

namespace {
uint32_t rd(Board& b, uint32_t a) { return b.read(a, AccessSize::Word).value; }
void wr(Board& b, uint32_t a, uint32_t v) { b.write(a, v, AccessSize::Word); }
} // namespace

TEST(ram_is_aliased_every_64k) {
    Board b;
    wr(b, 0x10, 0x12345678);
    EXPECT_EQ(rd(b, 0x10010), 0x12345678u);
    EXPECT_EQ(b.read(0x11, AccessSize::Byte).value, 0x56u);
}

TEST(unmapped_address_is_ignored_and_counted) {
    Board b;
    EXPECT_TRUE(!b.read(0x170000, AccessSize::Word).ok);   // the EMPTY slot
    EXPECT_TRUE(!b.write(0x170004, 1, AccessSize::Word));
    EXPECT_EQ(b.undecodedCount, 2u);
    EXPECT_EQ(b.lastUndecoded, 0x170004u);
}

namespace { uint64_t g_fakeNs = 0; uint64_t fakeClock() { return g_fakeNs; } }

TEST(timer_counts_down_in_real_time) {
    Board b;
    for (int i = 0; i < 2; ++i) b.timer(i).clock = &fakeClock;
    g_fakeNs = 5'000'000'000ull;
    const uint32_t freq = rd(b, addr::Timer0 + 0x4);
    EXPECT_EQ(freq, Timer::kDefaultFrequencyHz);
    EXPECT_EQ(rd(b, addr::Timer0), 0u);                 // idle at 0
    wr(b, addr::Timer0, freq / 10);                     // 100 ms delay, as in the spec example
    b.tick(50'000'000);                                 // CPU cycles must not move it
    EXPECT_EQ(rd(b, addr::Timer0), freq / 10);
    g_fakeNs += 50'000'000;                             // 50 ms later: half left
    EXPECT_EQ(rd(b, addr::Timer0), freq / 20);
    g_fakeNs += 49'999'000;
    EXPECT_TRUE(rd(b, addr::Timer0) != 0u);
    g_fakeNs += 1'000;                                  // exactly 100 ms
    EXPECT_EQ(rd(b, addr::Timer0), 0u);
    g_fakeNs += 10'000'000'000ull;                      // stays at 0, never wraps
    EXPECT_EQ(rd(b, addr::Timer0), 0u);
    wr(b, addr::Timer0 + 0x4, 123);                     // control is read-only
    EXPECT_EQ(rd(b, addr::Timer0 + 0x4), freq);
    wr(b, addr::Timer1, 1000);                          // timers are independent
    EXPECT_EQ(rd(b, addr::Timer1), 1000u);
    wr(b, addr::Timer1, 0);                             // writing 0 stops it
    EXPECT_EQ(rd(b, addr::Timer1), 0u);
}

TEST(led_matrix_shows_frame_only_after_flush) {
    Board b;
    wr(b, addr::LedMatrix + 0x100 + 4 * 5, 0x10);
    EXPECT_EQ(b.ledMatrix().shown[5], 0xffu);
    wr(b, addr::LedMatrix, 1);
    EXPECT_EQ(rd(b, addr::LedMatrix), 1u);   // busy flushing
    b.tick(10'000'000);
    EXPECT_EQ(rd(b, addr::LedMatrix), 0u);
    EXPECT_EQ(b.ledMatrix().shown[5], 0x10u);
}

TEST(lcd_rect_and_pixels) {
    Board b;
    const uint32_t L = addr::Lcd;
    wr(b, L + 0x44, 10); wr(b, L + 0x48, 12); wr(b, L + 0x4C, 20); wr(b, L + 0x50, 21); wr(b, L + 0x54, 0xF800);
    wr(b, L + 0x40, 1);
    EXPECT_EQ(rd(b, L), 1u);                                  // busy
    EXPECT_EQ(b.lcd().pixels[20 * 320 + 10], 0xF800u);
    EXPECT_EQ(b.lcd().pixels[21 * 320 + 12], 0xF800u);
    EXPECT_EQ(b.lcd().pixels[22 * 320 + 12], 0u);
    wr(b, L + 0x100 + (40 + 53 * 320) * 4, 0x07E0);           // dropped: still busy
    EXPECT_EQ(b.lcd().droppedWhileBusy, 1u);
    b.tick(1'000'000);
    wr(b, L + 0x100 + (40 + 53 * 320) * 4, 0x07E0);
    EXPECT_EQ(b.lcd().pixels[53 * 320 + 40], 0x07E0u);
}

TEST(switches_bits) {
    Board b;
    b.inputs().switches[0] = true;   // SW1
    b.inputs().switches[4] = true;   // SW5
    b.inputs().joystickButtons[1] = true;
    wr(b, addr::Switches + 4, 1);    // blue LED
    EXPECT_EQ(rd(b, addr::Switches), (1u << 4) | (1u << 0) | (1u << 9) | (1u << 11));
}

TEST(sensor_encodings) {
    Board b;
    b.inputs().temperatureC = 25.0f;
    EXPECT_EQ(rd(b, addr::Sensors), 0x0C8u);
    b.inputs().temperatureC = -0.125f;
    EXPECT_EQ(rd(b, addr::Sensors), 0x7FFu);
    b.inputs().magnetNear = true;
    EXPECT_EQ(rd(b, addr::Sensors + 0x2000), 1u);
}

TEST(buzzer_stops_after_duration) {
    Board b;
    wr(b, addr::Buzzer + 0, 34);
    wr(b, addr::Buzzer + 4, 10);     // 10 ms
    wr(b, addr::Buzzer + 8, 1);
    b.tick(400'000);
    EXPECT_EQ(rd(b, addr::Buzzer + 8), 1u);
    b.tick(200'000);
    EXPECT_EQ(rd(b, addr::Buzzer + 8), 0u);
}

TEST(rtc_bcd_rollover) {
    Board b;
    auto& r = b.rtc().regs;
    r[0] = 0x99; r[1] = 0x59; r[2] = 0x59; r[3] = 0x23;
    b.tick(500'000);                 // one hundredth
    EXPECT_EQ(r[0], 0x00u);
    EXPECT_EQ(r[1], 0x00u);
    EXPECT_EQ(r[3], 0x00u);
    wr(b, addr::Rtc + 0x08, 0x30);   // seconds
    EXPECT_EQ(rd(b, addr::Rtc) >> 31, 1u);   // write pending
}

TEST(touch_registers) {
    Board b;
    b.inputs().touching = true;
    b.inputs().touchX = 300;
    b.inputs().touchY = 200;
    const auto r = b.read(addr::Touch + 0x108, AccessSize::Word);   // TD_STATUS
    EXPECT_EQ(r.value, 1u);
    EXPECT_TRUE(r.stall > 0);
    const uint32_t x = ((rd(b, addr::Touch + 0x10C) & 0xf) << 8) | rd(b, addr::Touch + 0x110);
    const uint32_t y = ((rd(b, addr::Touch + 0x114) & 0xf) << 8) | rd(b, addr::Touch + 0x118);
    EXPECT_EQ(x, 300u);
    EXPECT_EQ(y, 200u);
}
