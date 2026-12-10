#include "ProgramLoader.h"

#include "core/Board.h"

#include <fstream>
#include <sstream>

namespace labboard {

LoadResult loadKmd(Board& board, const std::string& text) {
    LoadResult res;
    std::istringstream in(text);
    std::string line;
    bool sawHeader = false;
    while (std::getline(in, line)) {
        if (!sawHeader) {
            if (line.rfind("KMD", 0) == 0) { sawHeader = true; continue; }
            res.error = "not a KMD file (missing 'KMD' header)";
            return res;
        }
        if (line.rfind("Symbol Table", 0) == 0) break;
        const auto colon = line.find(':');
        if (colon == std::string::npos || colon == 0) continue;
        uint32_t address;
        try { address = static_cast<uint32_t>(std::stoul(line.substr(0, colon), nullptr, 16)); }
        catch (...) { continue; }   // e.g. symbol table lines starting with ':'

        std::istringstream data(line.substr(colon + 1, line.find(';') == std::string::npos ? std::string::npos
                                                                                           : line.find(';') - colon - 1));
        std::string tok;
        while (data >> tok) {
            const uint32_t v = static_cast<uint32_t>(std::stoul(tok, nullptr, 16));
            const AccessSize size = tok.size() <= 2 ? AccessSize::Byte : tok.size() <= 4 ? AccessSize::Half : AccessSize::Word;
            board.write(address, v, size);
            address += static_cast<uint32_t>(size);
            res.bytes += static_cast<uint32_t>(size);
        }
    }
    res.ok = sawHeader;
    if (!sawHeader) res.error = "empty file";
    return res;
}

LoadResult loadProgram(Board& board, const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {false, 0, "cannot open " + path};
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string content = ss.str();

    if (path.size() >= 4 && path.compare(path.size() - 4, 4, ".kmd") == 0) return loadKmd(board, content);

    // Raw binary image, loaded at address 0.
    LoadResult res;
    for (size_t i = 0; i < content.size(); ++i)
        board.write(static_cast<uint32_t>(i), static_cast<uint8_t>(content[i]), AccessSize::Byte);
    res.ok = true;
    res.bytes = static_cast<uint32_t>(content.size());
    return res;
}

} // namespace labboard
