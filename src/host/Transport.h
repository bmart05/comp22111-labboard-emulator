#pragma once
// Byte pipes the Bennett protocol can run over. All of them end up as a pair
// of POSIX file descriptors, so one FdTransport class covers every case.

#include <cstdint>
#include <memory>
#include <string>

namespace labboard {

class Transport {
public:
    virtual ~Transport() = default;
    virtual bool readExact(void* dst, size_t n) = 0;     // false on EOF / hang-up
    virtual bool writeAll(const void* src, size_t n) = 0;
    virtual std::string describe() const = 0;            // shown in the UI status bar
    virtual void hangUp() {}                             // make a blocked readExact return false (any thread)

    template <typename T> bool read(T& v) { return readExact(&v, sizeof v); }
    template <typename T> bool write(T v) { return writeAll(&v, sizeof v); }
};

// Reads from one fd, writes to another (same fd for sockets / ptys).
class FdTransport : public Transport {
public:
    FdTransport(int readFd, int writeFd, std::string what, bool owns);
    ~FdTransport() override;
    bool readExact(void* dst, size_t n) override;
    bool writeAll(const void* src, size_t n) override;
    std::string describe() const override { return what_; }
    void hangUp() override;
private:
    int rfd_, wfd_;
    std::string what_;
    bool owns_;
};

// stdin/stdout: used when Bennett launches us in place of its riscvemu.
std::unique_ptr<Transport> makeStdioTransport();

// Pseudo-terminal that looks like the board's USB serial port. Creates the
// pty, puts it in raw 8N1 mode and symlinks `linkPath` to the slave side so
// tools can open a stable path. Blocks in readExact until a client opens it.
std::unique_ptr<Transport> makePtyTransport(const std::string& linkPath);

// Unix socket server (one client at a time): used by the riscvemu shim so a
// board window that is already open can be driven by Bennett.
class SocketListener {
public:
    explicit SocketListener(std::string path);
    ~SocketListener();
    std::unique_ptr<Transport> accept();   // blocks for the next client
    const std::string& path() const { return path_; }
private:
    std::string path_;
    int fd_ = -1;
};

std::string defaultSocketPath();   // $XDG_RUNTIME_DIR/labboard.sock
std::string defaultPtyLink();      // ~/.local/share/labboard/ttyLABBOARD

} // namespace labboard
