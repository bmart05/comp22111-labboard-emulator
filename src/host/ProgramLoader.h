#pragma once
// Load a program straight into the board without Bennett, so the emulator
// can be used on its own: `labboard program.kmd`.

#include <cstdint>
#include <string>

namespace labboard {

class Board;

struct LoadResult {
    bool ok = false;
    uint32_t bytes = 0;      // how much was written
    std::string error;
};

// .kmd (riscasm -lk listing, what Bennett loads), or a raw .bin image at 0.
LoadResult loadProgram(Board& board, const std::string& path);

// Parse KMD text: lines "AAAAAAAA: <hex tokens> ; source". Token width sets
// the store size (2 hex digits = byte, 4 = half, 8 = word, little-endian).
LoadResult loadKmd(Board& board, const std::string& text);

} // namespace labboard
