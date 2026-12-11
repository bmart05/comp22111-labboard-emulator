// labboard: emulator of the COMP22111 ACS lab board.
//
//   labboard                  open the board window; Bennett can attach via the
//                             riscvemu shim (unix socket)
//   labboard prog.kmd         ...and load a program (add --run to start it)
//   labboard --stdio          speak Bennett's protocol on stdin/stdout (what
//                             the shim runs when no window is open)
//   labboard --pty            expose a fake serial port (~/.local/share/labboard/ttyLABBOARD)
//   --headless                no window (for tests / CI)
//   --speed <Hz|0>            emulated clock, default 50000000; 0 = unlimited
//   --cpi <n>                 clock cycles per instruction, default 1

#include "core/Board.h"
#include "cpu/Rv32Core.h"
#include "host/Machine.h"
#include "host/ProgramLoader.h"
#include "host/ProtocolServer.h"
#include "host/Transport.h"
#include "ui/App.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <mutex>
#include <thread>

using namespace labboard;

namespace {

struct Options {
    enum class Link { Socket, Stdio, Pty } link = Link::Socket;
    bool headless = false;
    bool run = false;
    uint64_t speedHz = 50'000'000;
    uint32_t cpi = 1;
    bool courseSubset = false;
    std::string program;
    std::string screenshot;
    std::string sourcePath;   // the .s a .kmd was assembled from, for Reload
};

void usage() {
    std::fprintf(stderr,
                 "usage: labboard [--stdio | --pty] [--headless] [--speed HZ] [--cpi N] [--course-isa] [--run] [program.s|.kmd|.bin]\n");
}

bool parse(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> const char* { return i + 1 < argc ? argv[++i] : nullptr; };
        if (a == "--stdio") o.link = Options::Link::Stdio;
        else if (a == "--pty") o.link = Options::Link::Pty;
        else if (a == "--headless") o.headless = true;
        else if (a == "--run") o.run = true;
        else if (a == "--course-isa") o.courseSubset = true;
        else if (a == "--speed") { const char* v = next(); if (!v) return false; o.speedHz = std::strtoull(v, nullptr, 0); }
        else if (a == "--cpi") { const char* v = next(); if (!v) return false; o.cpi = static_cast<uint32_t>(std::strtoul(v, nullptr, 0)); }
        else if (a == "--screenshot") { const char* v = next(); if (!v) return false; o.screenshot = v; }
        else if (a == "-h" || a == "--help") return false;
        else if (!a.empty() && a[0] == '-') { std::fprintf(stderr, "unknown option %s\n", a.c_str()); return false; }
        else o.program = a;
    }
    return true;
}

void setLink(AppStatus& st, std::string s) {
    std::lock_guard lk(st.mutex);
    st.link = std::move(s);
}

// Runs the Bennett side on its own thread: accept a connection, serve it,
// repeat (or quit, for stdio, when Bennett closes the pipe).
void linkThread(Options::Link kind, Machine& machine, AppStatus& st) {
    try {
        if (kind == Options::Link::Stdio) {
            auto t = makeStdioTransport();
            setLink(st, t->describe());
            ProtocolServer server(machine, *t);
            std::thread counter([&] { while (!st.quitRequested) { st.bennettCommands = server.commandsHandled(); std::this_thread::sleep_for(std::chrono::milliseconds(100)); } });
            server.serve();
            setLink(st, "Bennett disconnected");
            st.quitRequested = true;   // Bennett owns our lifetime in this mode
            counter.join();
            return;
        }
        if (kind == Options::Link::Pty) {
            auto t = makePtyTransport(defaultPtyLink());
            setLink(st, t->describe());
            ProtocolServer server(machine, *t);
            server.serve();
            return;
        }
        // Socket: each riscvemu shim (one per Bennett connection) is a client.
        // The newest client wins: a new Bennett takes the board over and the
        // previous connection is hung up, so a stale Bennett can never leave a
        // new one waiting.
        SocketListener listener(defaultSocketPath());
        setLink(st, "waiting (" + listener.path() + ")");
        std::mutex curMutex;
        std::shared_ptr<Transport> current;
        unsigned generation = 0;
        while (!st.quitRequested) {
            std::shared_ptr<Transport> t = listener.accept();
            if (!t) continue;
            unsigned gen;
            {
                std::lock_guard lk(curMutex);
                if (current) current->hangUp();
                current = t;
                gen = ++generation;
            }
            // Bennett expects a halted board it can load; it never sends Stop first.
            machine.stop();
            setLink(st, "Bennett connected (via riscvemu shim)");
            std::thread([&, t, gen] {
                ProtocolServer server(machine, *t);
                server.serve();
                st.bennettCommands += server.commandsHandled();
                std::lock_guard lk(curMutex);
                if (gen == generation) {
                    current.reset();
                    setLink(st, "disconnected; waiting (" + listener.path() + ")");
                }
            }).detach();
        }
    } catch (const std::exception& e) {
        setLink(st, std::string("link error: ") + e.what());
        std::fprintf(stderr, "labboard: %s\n", e.what());
    }
}

} // namespace

int main(int argc, char** argv) {
    Options opt;
    if (!parse(argc, argv, opt)) { usage(); return 2; }

    Board board;
    Rv32Core cpu(board);
    // LABBOARD_COURSE_ISA=1 turns the check on for windows the Bennett shim starts.
    if (const char* e = std::getenv("LABBOARD_COURSE_ISA"); e && *e && *e != '0') opt.courseSubset = true;
    cpu.setCourseSubset(opt.courseSubset);
    Machine machine(board, cpu);
    machine.setSpeedHz(opt.speedHz);
    machine.setCyclesPerInstruction(opt.cpi);

    if (!opt.program.empty() && opt.program.size() > 2 && opt.program.compare(opt.program.size() - 2, 2, ".s") == 0) {
        std::string kmd, log;   // assemble a .s first, like the window's Open button
        if (!assembleSource(opt.program, kmd, log)) { std::fprintf(stderr, "%s", log.c_str()); return 1; }
        opt.sourcePath = opt.program;
        opt.program = kmd;
    }
    if (!opt.program.empty()) {
        LoadResult r = loadProgram(board, opt.program);
        if (!r.ok) { std::fprintf(stderr, "labboard: %s\n", r.error.c_str()); return 1; }
        std::fprintf(stderr, "labboard: loaded %u bytes from %s\n", r.bytes, opt.program.c_str());
    }
    machine.start();
    if (opt.run) machine.run();

    AppStatus status;
    // The link thread blocks in read()/accept(); it is detached and dies with the process.
    std::thread(linkThread, opt.link, std::ref(machine), std::ref(status)).detach();

    int rc = 0;
    if (opt.headless) {
        while (!status.quitRequested) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    } else {
        App app(board, &machine, status);
        if (!app.init("ACS Lab Board emulator")) return 1;
        if (!opt.screenshot.empty()) app.screenshotTo(opt.screenshot, 2.0);
        if (!opt.program.empty()) app.setProgramPath(opt.sourcePath.empty() ? opt.program : opt.sourcePath);
        rc = app.run();
    }
    machine.shutdown();
    if (opt.link == Options::Link::Socket) std::remove(defaultSocketPath().c_str());
    std::_Exit(rc);   // don't wait for the detached link thread
}
