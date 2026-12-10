// Stand-in for Bennett's ./Utils/linux/riscv/riscvemu.
//
// Bennett (RISC-V module, "RISC-V Emulator" connection) starts riscvemu as a
// child process and speaks its binary protocol over the child's stdin/stdout.
// This shim gets installed in its place (in a private symlink copy of Bennett,
// see scripts/bennett-labboard.sh) and:
//   1. if a board window is already running (socket exists), pipes
//      stdin/stdout to it, so that window becomes the board Bennett drives;
//   2. otherwise execs `labboard --stdio`, which opens a new board window
//      and talks to Bennett directly.
// Bennett's own arguments (the handler .so path) are ignored.

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <string>
#include <ctime>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#ifndef LABBOARD_EXE
#define LABBOARD_EXE "labboard"
#endif

static std::string socketPath() {
    const char* rt = std::getenv("XDG_RUNTIME_DIR");
    return std::string(rt && *rt ? rt : "/tmp") + "/labboard.sock";
}

// Traffic log ($XDG_RUNTIME_DIR/labboard-bennett.log, first 4 MiB of a
// session): one line per read, "B>" = Bennett to board, "<B" = board to Bennett.
static FILE* g_log = nullptr;
static size_t g_logged = 0;
static void logBytes(const char* dir, const char* buf, ssize_t n) {
    if (!g_log || g_logged > (4u << 20)) return;
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    g_logged += static_cast<size_t>(std::fprintf(g_log, "%ld.%06ld %s", static_cast<long>(ts.tv_sec), ts.tv_nsec / 1000, dir));
    for (ssize_t i = 0; i < n; ++i) g_logged += static_cast<size_t>(std::fprintf(g_log, " %02x", static_cast<unsigned char>(buf[i])));
    std::fputc('\n', g_log);
    std::fflush(g_log);
}

static bool pump(int from, int to, const char* dir) {
    char buf[4096];
    const ssize_t n = ::read(from, buf, sizeof buf);
    if (n <= 0) return false;
    logBytes(dir, buf, n);
    for (ssize_t off = 0; off < n;) {
        const ssize_t w = ::write(to, buf + off, static_cast<size_t>(n - off));
        if (w <= 0) { if (errno == EINTR) continue; return false; }
        off += w;
    }
    return true;
}

int main() {
    const std::string path = socketPath();
    {
        const char* rt = std::getenv("XDG_RUNTIME_DIR");
        g_log = std::fopen((std::string(rt && *rt ? rt : "/tmp") + "/labboard-bennett.log").c_str(), "w");
    }
    const int s = ::socket(AF_UNIX, SOCK_STREAM, 0);
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path.c_str(), sizeof addr.sun_path - 1);

    if (s >= 0 && ::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0) {
        pollfd fds[2] = {{STDIN_FILENO, POLLIN, 0}, {s, POLLIN, 0}};
        for (;;) {
            if (::poll(fds, 2, -1) < 0) { if (errno == EINTR) continue; break; }
            if ((fds[0].revents & (POLLIN | POLLHUP)) && !pump(STDIN_FILENO, s, "B>")) break;
            if ((fds[1].revents & (POLLIN | POLLHUP)) && !pump(s, STDOUT_FILENO, "<B")) break;
        }
        return 0;
    }
    if (s >= 0) ::close(s);

    const char* exe = std::getenv("LABBOARD_EXE");
    if (!exe || !*exe) exe = LABBOARD_EXE;
    ::execlp(exe, exe, "--stdio", static_cast<char*>(nullptr));
    std::fprintf(stderr, "riscvemu-shim: cannot start %s: %s\n", exe, std::strerror(errno));
    return 1;
}
