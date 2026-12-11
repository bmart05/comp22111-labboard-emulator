#include "AudioOut.h"

#include "core/Board.h"
#include "periph/SoundAndI2c.h"

#include <SDL3/SDL.h>

#include <cmath>
#include <vector>

namespace labboard {

namespace {
constexpr int kRate = 48000;
constexpr int kTargetQueuedSamples = kRate / 20;   // keep ~50 ms queued
} // namespace

AudioOut::AudioOut(Board& board) : board_(board) {}

AudioOut::~AudioOut() {
    if (stream_) SDL_DestroyAudioStream(stream_);
}

bool AudioOut::open() {
    SDL_AudioSpec spec{SDL_AUDIO_F32, 1, kRate};
    stream_ = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (!stream_) {
        SDL_Log("labboard: no audio output (%s); continuing silently", SDL_GetError());
        return false;
    }
    SDL_ResumeAudioStreamDevice(stream_);
    return true;
}

void AudioOut::pump() {
    if (!stream_) return;
    const int queued = SDL_GetAudioStreamQueued(stream_) / static_cast<int>(sizeof(float));
    const int need = kTargetQueuedSamples - queued;
    if (need <= 0) return;

    // Snapshot the sound state once per frame; good enough at 60 fps.
    double buzzHz = 0;
    AudioDac dac;
    {
        std::lock_guard lk(board_.mutex());
        const Buzzer& b = board_.buzzer();
        if (b.playing) buzzHz = Buzzer::noteToHz(b.note);
        dac = board_.audio();
    }

    std::vector<float> buf(static_cast<size_t>(need));
    for (auto& s : buf) {
        float v = 0.0f;
        if (buzzHz > 0) {   // piezo: square wave
            buzzerPhase_ = std::fmod(buzzerPhase_ + buzzHz / kRate, 1.0);
            v += buzzerPhase_ < 0.5 ? 0.15f : -0.15f;
        }
        if (dac.status == 1 && dac.period != 0) {   // phase accumulator: smooth across period changes
            dacPhase_ = std::fmod(dacPhase_ + 1e9 / dac.period / kRate, 1.0);
            v += 0.3f * dac.sampleAtPhase(dacPhase_);
        } else if (dac.status == 0) {
            dacPhase_ = 0;                            // stop rewinds, pause keeps the position
        }
        s = muted ? 0.0f : v;
    }
    SDL_PutAudioStreamData(stream_, buf.data(), static_cast<int>(buf.size() * sizeof(float)));
}

} // namespace labboard
