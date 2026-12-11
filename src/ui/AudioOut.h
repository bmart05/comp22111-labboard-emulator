#pragma once
// Turns the buzzer and DAC registers into sound through an SDL3 audio stream.

#include <SDL3/SDL_audio.h>

namespace labboard {

class Board;

class AudioOut {
public:
    explicit AudioOut(Board& board);
    ~AudioOut();
    bool open();                    // open the default playback device (failure = silent, not fatal)
    void pump();                    // called every UI frame: top up the stream with ~50 ms of samples
    bool muted = false;
private:
    Board& board_;
    SDL_AudioStream* stream_ = nullptr;
    double buzzerPhase_ = 0, dacPhase_ = 0;   // 0..1 through each waveform
};

} // namespace labboard
