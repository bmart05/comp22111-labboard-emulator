#include "ProgramLoader.h"

#include "core/Board.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#include <sys/wait.h>
#include <unistd.h>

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

// ------------------------------------------------------------- assembling --
bool assembleSource(const std::string& sourcePath, std::string& kmdPath, std::string& log) {
    log.clear();
    const char* env = std::getenv("RISCASM");
    const std::string riscasm = env && *env ? env : "/opt/bennett/bin/Utils/linux/riscv/riscasm";
    const auto dot = sourcePath.find_last_of('.');
    const auto slash = sourcePath.find_last_of('/');
    kmdPath = (dot != std::string::npos && (slash == std::string::npos || dot > slash) ? sourcePath.substr(0, dot) : sourcePath) + ".kmd";

    int pipeFd[2];
    if (::pipe(pipeFd) != 0) { log = "cannot create a pipe"; return false; }
    const pid_t pid = ::fork();
    if (pid < 0) { ::close(pipeFd[0]); ::close(pipeFd[1]); log = "cannot start riscasm"; return false; }
    if (pid == 0) {   // child: riscasm with stdout+stderr into the pipe
        ::dup2(pipeFd[1], STDOUT_FILENO);
        ::dup2(pipeFd[1], STDERR_FILENO);
        ::close(pipeFd[0]);
        ::close(pipeFd[1]);
        ::execl(riscasm.c_str(), riscasm.c_str(), "-lk", kmdPath.c_str(), sourcePath.c_str(), static_cast<char*>(nullptr));
        std::fprintf(stderr, "cannot run %s: %s\n", riscasm.c_str(), std::strerror(errno));
        ::_exit(127);
    }
    ::close(pipeFd[1]);
    char buf[4096];
    for (ssize_t n; (n = ::read(pipeFd[0], buf, sizeof buf)) > 0;) log.append(buf, static_cast<size_t>(n));
    ::close(pipeFd[0]);
    int status = 0;
    ::waitpid(pid, &status, 0);
    // riscasm reports "Complete." even after errors, so look for its error
    // lines too ("... on line N of file: ...", "No output generated.").
    const bool failed = !WIFEXITED(status) || WEXITSTATUS(status) != 0 ||
                        log.find("No output generated") != std::string::npos ||
                        log.find(" on line ") != std::string::npos;
    return !failed;
}

} // namespace labboard

