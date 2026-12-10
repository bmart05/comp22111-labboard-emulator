#include "SoundAndI2c.h"

#include "Timing.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace labboard {

// ============================================================== Buzzer =====
uint32_t Buzzer::read(uint32_t offset, AccessSize) {
    switch (offset & 0xf) {
    case 0x0: return note;
    case 0x4: return durationMs;
    case 0x8: return playing ? 1 : 0;
    default:  return 0;
    }
}

void Buzzer::write(uint32_t offset, uint32_t value, AccessSize) {
    switch (offset & 0xf) {
    case 0x0: note = value & 0x7f; break;
    case 0x4: durationMs = value & 0xffff; break;
    case 0x8:
        playing = value & 1;
        if (playing) cyclesLeft_ = uint64_t(durationMs) * timing::kMillisecond;   // restart
        break;
    default: break;
    }
}

void Buzzer::tick(uint64_t cycles) {
    if (!playing) return;
    // Like the Verilog: a zero note or an elapsed duration ends playback.
    if (note == 0 || cyclesLeft_ <= cycles) { playing = false; cyclesLeft_ = 0; return; }
    cyclesLeft_ -= cycles;
}

void Buzzer::reset() { note = durationMs = 0; playing = false; cyclesLeft_ = 0; }

double Buzzer::noteToHz(uint32_t n) {
    if (n == 0 || n > 85) return 0.0;
    return 65.406 * std::pow(2.0, (static_cast<double>(n) - 1.0) / 12.0);   // note 1 = C2
}

// ============================================================ AudioDac =====
namespace {
constexpr uint32_t kAudPeriod = 0x0, kAudAmp = 0x4, kAudStatus = 0x8, kAudData = 0xC, kAudPhase = 0x10;
constexpr uint32_t kAudTable = 0x100, kAudTableEnd = 0x180;

double amplitudeScale(uint32_t a) {
    switch (a) {
    case 16: return 1.0;
    case 8: return 1.0 / 2;
    case 4: return 1.0 / 4;
    case 2: return 1.0 / 8;
    case 1: return 1.0 / 16;
    case 0: return 1.0 / 32;
    default: return 1.0;   // documented: anything else = full amplitude
    }
}
} // namespace

AudioDac::AudioDac() { reset(); }

uint32_t AudioDac::read(uint32_t offset, AccessSize) {
    offset &= 0xffff;
    switch (offset) {
    case kAudPeriod: return period;
    case kAudAmp: return amplitude;
    case kAudStatus: return status;
    case kAudData: return lastSample;
    case kAudPhase: return phase & 0x3f;
    default: break;
    }
    if (offset >= kAudTable && offset < kAudTableEnd) return table[(offset - kAudTable) >> 2];
    return 0;
}

void AudioDac::write(uint32_t offset, uint32_t value, AccessSize) {
    offset &= 0xffff;
    switch (offset) {
    case kAudPeriod: period = value; return;
    case kAudAmp: amplitude = value & 0xff; return;
    case kAudStatus:
        if ((value & 3) == 0) phaseCycles_ = 0;   // stop rewinds; pause (3) keeps position
        status = value & 3;
        return;
    default: break;
    }
    if (offset >= kAudTable && offset < kAudTableEnd) table[(offset - kAudTable) >> 2] = value & 0xfff;
}

void AudioDac::tick(uint64_t cycles) {
    if (status != 1 || period == 0) return;
    const uint64_t periodCycles = std::max<uint64_t>(1, uint64_t(period) / 20);   // 20 ns per cycle
    phaseCycles_ = (phaseCycles_ + cycles) % periodCycles;
    phase = static_cast<uint32_t>(phaseCycles_ * 32 / periodCycles);
    lastSample = table[phase & 31];
}

void AudioDac::reset() {
    period = 400000;   // DEFAULT_PERIOD_NS in AudioOutput.sv
    amplitude = 16;
    status = 0;
    phase = lastSample = 0;
    phaseCycles_ = 0;
    for (int i = 0; i < 32; ++i)   // default table: one sine cycle, 12-bit unsigned
        table[i] = static_cast<uint16_t>(std::lround(2047.5 + 2047.5 * std::sin(2 * M_PI * i / 32)));
}

float AudioDac::sampleAt(double seconds) const {
    if (status != 1 || period == 0) return 0.0f;
    const double freq = 1e9 / period;
    const double pos = std::fmod(seconds * freq, 1.0) * 32.0;
    const uint16_t s = table[static_cast<int>(pos) & 31];
    return static_cast<float>((s / 2047.5 - 1.0) * amplitudeScale(amplitude));
}

// ================================================================= RTC =====
namespace {
uint8_t toBcd(int v) { return static_cast<uint8_t>(((v / 10) << 4) | (v % 10)); }
int fromBcd(uint8_t v) { return (v >> 4) * 10 + (v & 0xf); }
constexpr uint64_t kHundredth = 500'000;   // cycles per 1/100 s
} // namespace

Rtc::Rtc() { reset(); }

void Rtc::loadHostTime() {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const std::time_t t = system_clock::to_time_t(now);
    std::tm lt{};
    localtime_r(&t, &lt);
    const auto ms = duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000;
    regs[0] = toBcd(static_cast<int>(ms / 10));
    regs[1] = toBcd(lt.tm_sec);
    regs[2] = toBcd(lt.tm_min);
    regs[3] = toBcd(lt.tm_hour);              // 24-hour mode (bit 6 clear)
    regs[4] = static_cast<uint8_t>(lt.tm_wday + 1);
    regs[5] = toBcd(lt.tm_mday);
    regs[6] = toBcd(lt.tm_mon + 1);
    regs[7] = toBcd(lt.tm_year % 100);
}

void Rtc::advanceHundredth() {
    static const int kDaysInMonth[] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    auto bump = [&](int i, int limit, int base) {   // returns true on carry
        int v = fromBcd(regs[i]) + 1;
        if (v >= limit) { regs[i] = toBcd(base); return true; }
        regs[i] = toBcd(v);
        return false;
    };
    if (!bump(0, 100, 0)) return;
    if (!bump(1, 60, 0)) return;
    if (!bump(2, 60, 0)) return;
    if (!bump(3, 24, 0)) return;
    regs[4] = static_cast<uint8_t>(regs[4] % 7 + 1);
    const int month = std::max(1, std::min(12, fromBcd(regs[6])));
    if (!bump(5, kDaysInMonth[month - 1] + 1, 1)) return;
    if (!bump(6, 13, 1)) return;
    bump(7, 100, 0);
}

uint32_t Rtc::read(uint32_t offset, AccessSize) {
    offset &= 0x3f;
    if (offset == 0) return (writePending_ ? 0x8000'0000u : 0u);   // bit31 = write pending, state idle
    const unsigned idx = (offset >> 2) - 1;
    return idx < regs.size() ? regs[idx] : 0;
}

void Rtc::write(uint32_t offset, uint32_t value, AccessSize) {
    offset &= 0xff;
    if (writePending_ || offset == 0) return;   // documented: writes while pending are ignored
    const unsigned idx = (offset >> 2) - 1;
    if (idx >= regs.size()) return;
    regs[idx] = static_cast<uint8_t>(value);
    writePending_ = timing::i2cTransfer(2);
}

void Rtc::tick(uint64_t cycles) {
    writePending_ = writePending_ > cycles ? writePending_ - cycles : 0;
    if (regs[12] & 0x80) return;   // EOSC set = oscillator stopped
    subCycles_ += cycles;
    while (subCycles_ >= kHundredth) { subCycles_ -= kHundredth; advanceHundredth(); }
}

void Rtc::reset() {
    regs.fill(0);
    loadHostTime();
    subCycles_ = writePending_ = 0;
}

// ======================================================= I2C controller =====
namespace {
enum : uint32_t { kIdle = 0, kBeginRead = 1, kBeginWrite = 2, kEndWrite = 3, kBusy = 4, kBusyRead = 5, kBusyWrite = 6 };
constexpr uint32_t kFifoSize = 32;
} // namespace

uint32_t I2cController::read(uint32_t offset, AccessSize) {
    switch (offset & 0xff) {
    case 0x00: return status_;
    case 0x04: return regAddr_;
    case 0x08: return devAddr_;
    case 0x0C: return readCount_;
    case 0x10: return static_cast<uint32_t>(rx_.size());
    case 0x14: {
        if (rx_.empty()) return 0;
        uint8_t b = rx_.front();
        rx_.pop_front();
        return b;
    }
    case 0x18: return kFifoSize;
    default: return 0;
    }
}

void I2cController::write(uint32_t offset, uint32_t value, AccessSize) {
    switch (offset & 0xff) {
    case 0x00:
        if (value == kBeginRead && status_ == kIdle) {
            rx_.clear();
            status_ = kBusyRead;
            busy_ = timing::i2cTransfer(1) + timing::i2cTransfer(readCount_);
        } else if (value == kBeginWrite && status_ == kIdle) {
            tx_.clear();
            status_ = kBeginWrite;   // collecting bytes until End Write
        } else if (value == kEndWrite && status_ == kBeginWrite) {
            status_ = kBusyWrite;
            busy_ = timing::i2cTransfer(1 + tx_.size());
        }
        break;
    case 0x04: regAddr_ = value & 0xff; break;
    case 0x08: devAddr_ = value & 0x7f; break;
    case 0x0C: readCount_ = std::min<uint32_t>(value, kFifoSize); break;
    case 0x14: if (tx_.size() < kFifoSize) tx_.push_back(static_cast<uint8_t>(value)); break;
    default: break;
    }
}

void I2cController::tick(uint64_t cycles) {
    if (busy_ == 0) return;
    if (busy_ > cycles) { busy_ -= cycles; return; }
    busy_ = 0;
    // Transaction finished: move data between the FIFOs and the fake devices.
    auto key = [&](uint32_t reg) { return static_cast<uint16_t>((devAddr_ << 8) | (reg & 0xff)); };
    if (status_ == kBusyRead) {
        for (uint32_t i = 0; i < readCount_; ++i) rx_.push_back(scratch_[key(regAddr_ + i)]);
    } else if (status_ == kBusyWrite) {
        uint32_t i = 0;
        for (uint8_t b : tx_) scratch_[key(regAddr_ + i++)] = b;
        tx_.clear();
    }
    status_ = kIdle;
}

void I2cController::reset() {
    status_ = regAddr_ = devAddr_ = readCount_ = 0;
    rx_.clear(); tx_.clear(); scratch_.clear();
    busy_ = 0;
}

} // namespace labboard
