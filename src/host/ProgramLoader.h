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

// Assemble a .s file with Bennett's riscasm into a .kmd beside it
// (riscasm -lk prog.kmd prog.s). riscasm is $RISCASM, else Bennett's copy in
// /opt/bennett. On success `kmdPath` names the listing; `log` gets what
// riscasm printed either way (errors name the line).
bool assembleSource(const std::string& sourcePath, std::string& kmdPath, std::string& log);

// Parse KMD text: lines "AAAAAAAA: <hex tokens> ; source". Token width sets
// the store size (2 hex digits = byte, 4 = half, 8 = word, little-endian).
LoadResult loadKmd(Board& board, const std::string& text);

} // namespace labboard
