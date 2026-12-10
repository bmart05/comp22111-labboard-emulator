#include "Transport.h"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <poll.h>
#include <stdexcept>
#include <sys/socket.h>
#include <sys/un.h>
#include <termios.h>
#include <unistd.h>

namespace labboard {

FdTransport::FdTransport(int readFd, int writeFd, std::string what, bool owns)
    : rfd_(readFd), wfd_(writeFd), what_(std::move(what)), owns_(owns) {}

FdTransport::~FdTransport() {
    if (!owns_) return;
    ::close(rfd_);
    if (wfd_ != rfd_) ::close(wfd_);
}

void FdTransport::hangUp() {
    ::shutdown(rfd_, SHUT_RDWR);   // sockets: wakes a blocked read with EOF
}

bool FdTransport::readExact(void* dst, size_t n) {
    auto* p = static_cast<uint8_t*>(dst);
    while (n) {
        const ssize_t r = ::read(rfd_, p, n);
        if (r > 0) { p += r; n -= static_cast<size_t>(r); continue; }
        if (r == 0) return false;                       // EOF: Bennett closed / killed us
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EIO) {          // pty with no client yet
            pollfd pfd{rfd_, POLLIN, 0};
            ::poll(&pfd, 1, 50);
            if (errno == EIO) ::usleep(50'000);
            continue;
        }
        return false;
    }
    return true;
}

bool FdTransport::writeAll(const void* src, size_t n) {
    const auto* p = static_cast<const uint8_t*>(src);
    while (n) {
        const ssize_t w = ::write(wfd_, p, n);
        if (w > 0) { p += w; n -= static_cast<size_t>(w); continue; }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && errno == EAGAIN) { pollfd pfd{wfd_, POLLOUT, 0}; ::poll(&pfd, 1, 50); continue; }
        return false;
    }
    return true;
}

std::unique_ptr<Transport> makeStdioTransport() {
    // Anything else printing to stdout would corrupt the protocol, so point
    // fd 1 at stderr and keep a private copy for protocol replies.
    const int out = ::dup(STDOUT_FILENO);
    ::dup2(STDERR_FILENO, STDOUT_FILENO);
    return std::make_unique<FdTransport>(STDIN_FILENO, out, "Bennett (stdio)", false);
}

std::unique_ptr<Transport> makePtyTransport(const std::string& linkPath) {
    const int master = ::posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0 || ::grantpt(master) != 0 || ::unlockpt(master) != 0)
        throw std::runtime_error("cannot create pseudo-terminal");
    const char* slave = ::ptsname(master);

    termios tio{};
    ::tcgetattr(master, &tio);
    ::cfmakeraw(&tio);                 // 8N1, no echo, no line editing
    ::cfsetspeed(&tio, B115200);
    ::tcsetattr(master, TCSANOW, &tio);

    // Keep the slave open ourselves so reads don't fail with EIO between clients.
    const int keepAlive = ::open(slave, O_RDWR | O_NOCTTY);
    (void)keepAlive;

    std::filesystem::create_directories(std::filesystem::path(linkPath).parent_path());
    std::filesystem::remove(linkPath);
    std::filesystem::create_symlink(slave, linkPath);
    return std::make_unique<FdTransport>(master, master, std::string("serial ") + linkPath + " -> " + slave, true);
}

SocketListener::SocketListener(std::string path) : path_(std::move(path)) {
    fd_ = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd_ < 0) throw std::runtime_error("socket() failed");
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::strncpy(addr.sun_path, path_.c_str(), sizeof addr.sun_path - 1);
    ::unlink(path_.c_str());
    if (::bind(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0 || ::listen(fd_, 1) != 0)
        throw std::runtime_error("cannot listen on " + path_);
}

SocketListener::~SocketListener() {
    if (fd_ >= 0) ::close(fd_);
    ::unlink(path_.c_str());
}

std::unique_ptr<Transport> SocketListener::accept() {
    const int c = ::accept4(fd_, nullptr, nullptr, SOCK_CLOEXEC);
    if (c < 0) return nullptr;
    return std::make_unique<FdTransport>(c, c, "Bennett (socket)", true);
}

std::string defaultSocketPath() {
    const char* rt = std::getenv("XDG_RUNTIME_DIR");
    return std::string(rt && *rt ? rt : "/tmp") + "/labboard.sock";
}

std::string defaultPtyLink() {
    const char* home = std::getenv("HOME");
    return std::string(home ? home : "/tmp") + "/.local/share/labboard/ttyLABBOARD";
}

} // namespace labboard
