// Drives ProtocolServer over a socketpair exactly as Bennett would: one
// command byte, big-endian operands, and checks the reply bytes.

#include "Test.h"

#include <chrono>

#include "core/Board.h"
#include "cpu/Rv32Core.h"
#include "host/Machine.h"
#include "host/ProtocolServer.h"
#include "host/Transport.h"

#include <poll.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

using namespace labboard;

namespace {

struct Bennett {
    Board board;
    Rv32Core cpu{board};
    Machine machine{board, cpu};
    int fds[2];
    std::unique_ptr<FdTransport> serverSide;
    std::unique_ptr<ProtocolServer> server;
    std::thread thread;

    Bennett() {
        socketpair(AF_UNIX, SOCK_STREAM, 0, fds);
        serverSide = std::make_unique<FdTransport>(fds[1], fds[1], "test", false);
        server = std::make_unique<ProtocolServer>(machine, *serverSide);
        machine.setSpeedHz(0);
        machine.start();
        thread = std::thread([this] { server->serve(); });
    }
    ~Bennett() {
        shutdown(fds[0], SHUT_RDWR);
        thread.join();
        machine.shutdown();
        close(fds[0]); close(fds[1]);
    }
    void w8(uint8_t v) { (void)!write(fds[0], &v, 1); }
    void w32(uint32_t v) { for (int s = 24; s >= 0; s -= 8) w8(uint8_t(v >> s)); }
    uint8_t r8() {
        pollfd p{fds[0], POLLIN, 0};
        if (poll(&p, 1, 2000) <= 0) { std::printf("    (timeout waiting for reply)\n"); ++t::failures(); return 0xEE; }
        uint8_t v = 0;
        (void)!read(fds[0], &v, 1);
        return v;
    }
    uint32_t r32() { uint32_t v = 0; for (int i = 0; i < 4; ++i) v = (v << 8) | r8(); return v; }
    bool quiet() { pollfd p{fds[0], POLLIN, 0}; return poll(&p, 1, 100) == 0; }
};

} // namespace

TEST(protocol_reset_status_and_stop) {
    Bennett b;
    b.w8(0x04);
    EXPECT_EQ(b.r8(), 0xffu);
    b.w8(0x05);
    EXPECT_EQ(b.r8(), 0x00u);       // Reset
    EXPECT_EQ(b.r8(), 0x00u);       // privilege
    EXPECT_EQ(b.r32(), 0u);
    EXPECT_EQ(b.r32(), 0u);
    b.w8(0x21);
    EXPECT_EQ(b.r8(), 0x21u);
    EXPECT_TRUE(b.quiet());
}

TEST(protocol_load_step_and_read_registers) {
    Bennett b;
    b.w8(0x04); b.r8();
    // MemWrite32 @0, 3 words: addi x1,x0,5 ; addi x2,x1,1 ; ebreak
    b.w8(0x4a); b.w32(0); b.w8(3);
    b.w32(enc::addi(1, 0, 5)); b.w32(enc::addi(2, 1, 1)); b.w32(enc::ebreak);
    EXPECT_TRUE(b.quiet());          // no ack for writes
    // MemRead8 back: little-endian bytes of 0x00500093
    b.w8(0x40); b.w32(0); b.w8(4);
    EXPECT_EQ(b.r8(), 0x93u); EXPECT_EQ(b.r8(), 0x00u); EXPECT_EQ(b.r8(), 0x50u); EXPECT_EQ(b.r8(), 0x00u);
    // step 1
    b.w8(0x80); b.w32(1);
    EXPECT_EQ(b.r8(), 0x80u);
    b.w8(0x05);
    EXPECT_EQ(b.r8(), 0x46u);        // Stopped (user) after a step
    b.r8();
    EXPECT_EQ(b.r32(), 1u);
    b.r32();
    // registers x0..x2 and PC (index 32)
    b.w8(0x52); b.w32(0); b.w8(3);
    EXPECT_EQ(b.r32(), 0u); EXPECT_EQ(b.r32(), 5u); EXPECT_EQ(b.r32(), 0u);
    b.w8(0x52); b.w32(32); b.w8(1);
    EXPECT_EQ(b.r32(), 4u);
    // free run to the ebreak
    b.w8(0x80); b.w32(0);
    EXPECT_EQ(b.r8(), 0x80u);
    usleep(50'000);
    b.w8(0x05);
    EXPECT_EQ(b.r8(), 0x44u);        // Stopped (programme)
    b.r8(); b.r32(); b.r32();
    b.w8(0x52); b.w32(2); b.w8(1);
    EXPECT_EQ(b.r32(), 6u);
    // register write
    b.w8(0x5a); b.w32(5); b.w8(1); b.w32(0xdeadbeef);
    b.w8(0x52); b.w32(5); b.w8(1);
    EXPECT_EQ(b.r32(), 0xdeadbeefu);
    EXPECT_TRUE(b.quiet());
}

TEST(protocol_breakpoints) {
    Bennett b;
    b.w8(0x30);
    EXPECT_EQ(b.r8(), 0u);
    b.w8(0x31); b.w8(2); b.w32(0x40);
    b.w8(0x30);
    EXPECT_EQ(b.r8(), 1u);
    EXPECT_EQ(b.r8(), 2u);
    EXPECT_EQ(b.r32(), 0x40u);
    // program: addi loop up to 0x40, breakpoint should stop there
    b.w8(0x4a); b.w32(0); b.w8(17);
    for (int i = 0; i < 17; ++i) b.w32(enc::addi(1, 1, 1));
    b.w8(0x80); b.w32(0); b.r8();
    usleep(50'000);
    b.w8(0x05);
    EXPECT_EQ(b.r8(), 0x40u);
    b.r8(); b.r32(); b.r32();
    b.w8(0x52); b.w32(32); b.w8(1);
    EXPECT_EQ(b.r32(), 0x40u);
}

TEST(protocol_features_uart_terminal_and_magic) {
    Bennett b;
    b.w8(0xf9);
    EXPECT_EQ(b.r8(), 0u); EXPECT_EQ(b.r8(), 1u);             // count = 1
    EXPECT_EQ(b.r8(), 0x10u); EXPECT_EQ(b.r8(), 0x00u);       // BreakpointCount
    EXPECT_EQ(b.r32(), 4u);
    b.w8(0xfe);
    EXPECT_EQ(b.r8(), 0x21u);
    EXPECT_EQ(b.r8(), 0xf0u); EXPECT_EQ(b.r8(), 0x0du);
    EXPECT_EQ(b.r32(), 0xdeadbeefu);
    // program writes 'A' to the UART; Bennett's terminal reads it
    b.board.write(0x120000 + 0x4, 'A', AccessSize::Word);
    b.w8(0x10); b.w8(0);
    EXPECT_EQ(b.r8(), 0xffu);
    EXPECT_EQ(b.r8(), uint8_t('A'));
    EXPECT_EQ(b.r8(), 0x00u);
    // key typed in Bennett's terminal reaches the program
    b.w8(0x11); b.w8(0); b.w8('z');
    EXPECT_EQ(b.r8(), 0xffu);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));   // one character time on the wire
    {
        std::lock_guard lk(b.board.mutex());
        EXPECT_EQ(b.board.read(0x120000 + 0x8, AccessSize::Word).value, 1u);
        EXPECT_EQ(b.board.read(0x120000 + 0xC, AccessSize::Word).value, uint32_t('z'));
    }
    EXPECT_TRUE(b.quiet());
}
