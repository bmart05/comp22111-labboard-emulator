#include "App.h"

#include "AudioOut.h"
#include "core/Board.h"
#include "host/Machine.h"
#include "host/ProgramLoader.h"
#include "periph/DisplayDevices.h"
#include "periph/SimpleDevices.h"
#include "periph/SoundAndI2c.h"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace labboard {

namespace { constexpr float kBoardSideColumn = 480.0f; }   // LED matrix, indicators, switches, joysticks

namespace {

const char* statusName(ProcessorStatus s) {
    switch (s) {
    case ProcessorStatus::Reset: return "Reset";
    case ProcessorStatus::Busy: return "Busy";
    case ProcessorStatus::BusyStepping: return "Stepping";
    case ProcessorStatus::StoppedBreakpoint: return "Stopped (breakpoint)";
    case ProcessorStatus::StoppedWatchpoint: return "Stopped (watchpoint)";
    case ProcessorStatus::StoppedProgramme: return "Stopped (ebreak)";
    case ProcessorStatus::StoppedHardware: return "Stopped (fault)";
    case ProcessorStatus::StoppedUser: return "Stopped";
    case ProcessorStatus::HandlingEcall: return "Stopped (ecall)";
    case ProcessorStatus::Running: return "Running";
    }
    return "?";
}

const char* kAbiNames[32] = {"zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0",
                             "a1",   "a2", "a3", "a4", "a5", "a6", "a7", "s2", "s3", "s4", "s5",
                             "s6",   "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};

struct SpeedOption { const char* label; uint64_t hz; };
constexpr SpeedOption kSpeeds[] = {
    {"1 kHz (watch it go)", 1'000}, {"50 MHz (board speed)", 50'000'000}, {"5 MHz", 5'000'000},
    {"500 kHz", 500'000}, {"Unlimited", 0},
};

ImU32 rgb(uint32_t c, int alpha = 255) { return IM_COL32((c >> 16) & 0xff, (c >> 8) & 0xff, c & 0xff, alpha); }

// A round "LED" with a soft glow when lit.
void led(ImDrawList* dl, ImVec2 centre, float r, uint32_t colour, bool lit) {
    if (lit) dl->AddCircleFilled(centre, r * 1.6f, rgb(colour, 60));
    dl->AddCircleFilled(centre, r, lit ? rgb(colour) : IM_COL32(40, 40, 44, 255));
    dl->AddCircle(centre, r, IM_COL32(20, 20, 20, 255), 0, 1.5f);
}

} // namespace

App::App(Board& board, Machine* machine, AppStatus& status) : board_(board), machine_(machine), status_(status) {}

App::~App() {
    delete audio_;
    if (renderer_) {
        ImGui_ImplSDLRenderer3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
    }
    if (lcdTexture_) SDL_DestroyTexture(lcdTexture_);
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    SDL_Quit();
}

bool App::init(const char* title) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }
    window_ = SDL_CreateWindow(title, 1600, 900, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window_) { std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); return false; }
    renderer_ = SDL_CreateRenderer(window_, nullptr);
    if (!renderer_) { std::fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError()); return false; }
    // No vsync: on Wayland a hidden/occluded window gets no frame callbacks,
    // and a vsynced present then blocks forever. We pace frames ourselves.
    SDL_SetRenderVSync(renderer_, 0);

    lcdTexture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, Lcd::kWidth, Lcd::kHeight);
    SDL_SetTextureScaleMode(lcdTexture_, SDL_SCALEMODE_NEAREST);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    // No keyboard navigation: the arrow keys, Space, WASD and E drive the joysticks.
    io.IniFilename = nullptr;
    ImGui::StyleColorsDark();
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = 4; st.FrameRounding = 3; st.GrabRounding = 3;

    ImGui_ImplSDL3_InitForSDLRenderer(window_, renderer_);
    ImGui_ImplSDLRenderer3_Init(renderer_);

    audio_ = new AudioOut(board_);
    audio_->open();   // no audio device is not fatal
    return true;
}

int App::run() {
    bool done = false;
    uint64_t nextFrame = SDL_GetTicksNS();
    while (!done && !status_.quitRequested) {
        // ~60 fps pacing
        const uint64_t now = SDL_GetTicksNS();
        if (now < nextFrame) SDL_DelayNS(nextFrame - now);
        nextFrame = std::max<uint64_t>(nextFrame + 16666667ull, SDL_GetTicksNS());
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            ImGui_ImplSDL3_ProcessEvent(&e);
            if (e.type == SDL_EVENT_QUIT) done = true;
            if (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && e.window.windowID == SDL_GetWindowID(window_)) done = true;
            if (e.type == SDL_EVENT_DROP_FILE && e.drop.data) requestLoad(e.drop.data);   // drag a program onto the window
        }
        if (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) { SDL_Delay(20); continue; }
        if (++frames_ == 1 || frames_ == 120) SDL_Log("labboard: frame %llu (%s video driver)", (unsigned long long)frames_, SDL_GetCurrentVideoDriver());

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        frame();
        ImGui::Render();
        // HiDPI: ImGui works in window coordinates, the renderer in pixels.
        const ImGuiIO& io = ImGui::GetIO();
        SDL_SetRenderScale(renderer_, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        SDL_SetRenderDrawColor(renderer_, 24, 26, 30, 255);
        SDL_RenderClear(renderer_);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer_);
        if (!shotPath_.empty() && ImGui::GetTime() >= shotAt_) {
            if (SDL_Surface* shot = SDL_RenderReadPixels(renderer_, nullptr)) {
                if (!SDL_SaveBMP(shot, shotPath_.c_str())) SDL_Log("screenshot: %s", SDL_GetError());
                SDL_DestroySurface(shot);
            } else {
                SDL_Log("screenshot: %s", SDL_GetError());
            }
            shotPath_.clear();
        }
        SDL_RenderPresent(renderer_);
        if (audio_) audio_->pump();
    }
    status_.quitRequested = true;
    return 0;
}

void App::frame() {
    handleKeyboard();
    {
        // Drain new UART output into our own scrollback while holding the lock.
        std::lock_guard lk(board_.mutex());
        auto& log = board_.uart().txLog;
        if (!log.empty()) { uartLog_ += log; log.clear(); }
        if (uartLog_.size() > 200'000) uartLog_.erase(0, uartLog_.size() - 100'000);
        for (int i = 0; i < 8; ++i) board_.inputs().switches[i] = switchLatched_[i] || switchHeld_[i] || switchMouse_[i];
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("Lab board", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);

    const float statusH = ImGui::GetFrameHeightWithSpacing();
    // The LCD is portrait (240x320): scale it to fill the window height, and
    // put the rest of the board in a column beside it.
    const float lcdAvailH = vp->WorkSize.y - statusH - ImGui::GetTextLineHeightWithSpacing() - 40;
    lcdScale_ = std::clamp(std::floor(lcdAvailH / Lcd::kHeight * 4) / 4, 1.0f, 3.0f);
    const float leftW = Lcd::kWidth * lcdScale_ + kBoardSideColumn + ImGui::GetStyle().WindowPadding.x * 2 + 30;
    ImGui::BeginChild("board", ImVec2(leftW, -statusH), ImGuiChildFlags_Borders);
    drawBoardPanel();
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("controls", ImVec2(0, -statusH), ImGuiChildFlags_Borders);
    drawControlPanel();
    ImGui::EndChild();
    drawStatusBar();
    ImGui::End();
}

void App::handleKeyboard() {
    ImGuiIO& io = ImGui::GetIO();
    const bool typing = io.WantTextInput;
    static const ImGuiKey kKeys[8] = {ImGuiKey_1, ImGuiKey_2, ImGuiKey_3, ImGuiKey_4,
                                      ImGuiKey_5, ImGuiKey_6, ImGuiKey_7, ImGuiKey_8};
    for (int i = 0; i < 8; ++i) switchHeld_[i] = !typing && ImGui::IsKeyDown(kKeys[i]);
    // Arrow keys + Space = joystick 1 and its button; WASD + E = joystick 2.
    auto axis = [&](ImGuiKey neg, ImGuiKey pos) {
        return typing ? 0 : int(ImGui::IsKeyDown(pos)) - int(ImGui::IsKeyDown(neg));
    };
    keyJoy_[0][0] = axis(ImGuiKey_LeftArrow, ImGuiKey_RightArrow);
    keyJoy_[0][1] = axis(ImGuiKey_UpArrow, ImGuiKey_DownArrow);
    keyJoy_[1][0] = axis(ImGuiKey_A, ImGuiKey_D);
    keyJoy_[1][1] = axis(ImGuiKey_W, ImGuiKey_S);
    keyJoyButton_[0] = !typing && ImGui::IsKeyDown(ImGuiKey_Space);
    keyJoyButton_[1] = !typing && ImGui::IsKeyDown(ImGuiKey_E);
    if (!machine_ || typing) return;
    if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) { if (io.KeyShift) machine_->stop(); else machine_->run(); }
    if (ImGui::IsKeyPressed(ImGuiKey_F10)) machine_->step(1);
}

// ------------------------------------------------------------- board side --

void App::drawBoardPanel() {
    ImGui::BeginGroup();
    drawLcd();
    ImGui::EndGroup();
    ImGui::SameLine(0, 20);
    ImGui::BeginGroup();
    ImGui::BeginGroup();
    drawLedMatrix();
    ImGui::EndGroup();
    ImGui::SameLine(0, 24);
    ImGui::BeginGroup();
    drawIndicators();
    ImGui::EndGroup();
    ImGui::Separator();
    drawSwitches();
    ImGui::Separator();
    drawJoysticks();
    ImGui::EndGroup();
}

void App::uploadLcdTexture() {
    std::lock_guard lk(board_.mutex());
    Lcd& lcd = board_.lcd();
    if (lcd.frameVersion == lcdVersionShown_) return;
    SDL_UpdateTexture(lcdTexture_, nullptr, lcd.pixels.data(), Lcd::kWidth * 2);
    lcdVersionShown_ = lcd.frameVersion;
}

void App::drawLcd() {
    uploadLcdTexture();
    bool on, sleeping;
    uint64_t dropped;
    {
        std::lock_guard lk(board_.mutex());
        on = board_.lcd().displayOn; sleeping = board_.lcd().sleeping; dropped = board_.lcd().droppedWhileBusy;
    }
    ImGui::TextUnformatted("LCD 240x320 (click/drag to touch)");
    const ImVec2 size(Lcd::kWidth * lcdScale_, Lcd::kHeight * lcdScale_);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("lcd", size);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(p0.x - 6, p0.y - 6), ImVec2(p0.x + size.x + 6, p0.y + size.y + 6), IM_COL32(10, 10, 12, 255), 6);
    if (on && !sleeping) {
        dl->AddImage(ImTextureRef(reinterpret_cast<ImTextureID>(lcdTexture_)), p0, ImVec2(p0.x + size.x, p0.y + size.y));
    } else {
        dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), IM_COL32(8, 8, 10, 255));
        const char* msg = sleeping ? "display asleep: send Exit Sleep + Display On" : "display off: send Display On";
        dl->AddText(ImVec2(p0.x + 12, p0.y + 12), IM_COL32(120, 120, 130, 255), msg);
    }

    // Touch: hold the mouse button on the screen.
    const bool touching = ImGui::IsItemActive();
    {
        std::lock_guard lk(board_.mutex());
        auto& in = board_.inputs();
        in.touching = touching;
        if (touching) {
            const ImVec2 m = ImGui::GetIO().MousePos;
            in.touchX = static_cast<uint16_t>(std::clamp((m.x - p0.x) / lcdScale_, 0.0f, Lcd::kWidth - 1.0f));
            in.touchY = static_cast<uint16_t>(std::clamp((m.y - p0.y) / lcdScale_, 0.0f, Lcd::kHeight - 1.0f));
        }
    }
    if (touching) dl->AddCircle(ImGui::GetIO().MousePos, 10, IM_COL32(255, 255, 255, 140), 0, 2);
    if (dropped) {
        ImGui::TextColored(ImVec4(1, 0.7f, 0.2f, 1), "%llu LCD command(s) sent while busy were ignored (poll status first)",
                           static_cast<unsigned long long>(dropped));
    }
}

void App::drawLedMatrix() {
    std::array<uint8_t, 64> shown;
    bool flushing;
    {
        std::lock_guard lk(board_.mutex());
        shown = board_.ledMatrix().shown;
        flushing = board_.ledMatrix().flush.busy();
    }
    ImGui::Text("LED matrix%s", flushing ? " (flushing)" : "");
    const float cell = 22.0f, r = 8.5f;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + cell * 8 + 8, p0.y + cell * 8 + 8), IM_COL32(15, 15, 18, 255), 4);
    for (int i = 0; i < 64; ++i) {
        const ImVec2 c(p0.x + 4 + cell * (i % 8) + cell / 2, p0.y + 4 + cell * (i / 8) + cell / 2);
        led(dl, c, r, LedMatrix::toRgb(shown[i]), shown[i] != 0xff);
    }
    ImGui::Dummy(ImVec2(cell * 8 + 8, cell * 8 + 8));
    if (ImGui::IsItemHovered()) {
        const ImVec2 m = ImGui::GetIO().MousePos;
        const int col = static_cast<int>((m.x - p0.x - 4) / cell), row = static_cast<int>((m.y - p0.y - 4) / cell);
        if (col >= 0 && col < 8 && row >= 0 && row < 8)
            ImGui::SetTooltip("index %d (row %d, col %d) = 0x%02x\naddress 0x%06x", row * 8 + col, row, col,
                              shown[row * 8 + col], addr::LedMatrix + 0x100 + 4 * (row * 8 + col));
    }
}

void App::drawIndicators() {
    uint32_t blue;
    bool haptic, buzz, dac;
    uint32_t note, rtcH, rtcM, rtcS;
    {
        std::lock_guard lk(board_.mutex());
        blue = board_.switches().blueLeds;
        haptic = board_.haptic().on;
        buzz = board_.buzzer().playing;
        note = board_.buzzer().note;
        dac = board_.audio().status == 1;
        rtcH = board_.rtc().regs[3]; rtcM = board_.rtc().regs[2]; rtcS = board_.rtc().regs[1];
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto row = [&](const char* label, uint32_t colour, bool lit, const char* extra = "") {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        led(dl, ImVec2(p.x + 9, p.y + 9), 7, colour, lit);
        ImGui::Dummy(ImVec2(20, 18));
        ImGui::SameLine();
        ImGui::Text("%s%s", label, extra);
    };
    for (int i = 0; i < 3; ++i) {
        char label[16];
        std::snprintf(label, sizeof label, "Blue LED %d", i + 1);
        row(label, 0x3080ff, (blue >> i) & 1);
    }
    // Shake the label when the haptic motor runs.
    if (haptic) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::sin(ImGui::GetTime() * 60.0) * 2.0f);
    row("Haptic motor", 0xffa020, haptic);
    char buf[48] = "";
    if (buzz) std::snprintf(buf, sizeof buf, "  note %u, %.0f Hz", note, Buzzer::noteToHz(note));
    row("Buzzer", 0x30ff60, buzz, buf);
    row("Audio DAC", 0xff40c0, dac);
    ImGui::Spacing();
    ImGui::Text("RTC %02x:%02x:%02x", rtcH & 0x3f, rtcM, rtcS);
    if (audio_) ImGui::Checkbox("Mute sound", &audio_->muted);
}

void App::drawSwitches() {
    // On the board SW1-8 are push buttons (a scanned key matrix), so they are
    // only "on" while held. Right-click latches one down for testing.
    ImGui::TextUnformatted("Buttons SW1-8 (hold with mouse or keys 1-8; right-click latches)");
    for (int i = 0; i < 8; ++i) {
        if (i) ImGui::SameLine();
        const bool down = switchLatched_[i] || switchHeld_[i] || switchMouse_[i];
        ImGui::PushID(i);
        ImGui::PushStyleColor(ImGuiCol_Button, down ? ImVec4(0.85f, 0.25f, 0.2f, 1) : ImVec4(0.25f, 0.27f, 0.3f, 1));
        char label[8];
        std::snprintf(label, sizeof label, "SW%d", i + 1);
        ImGui::Button(label, ImVec2(52, 34));
        switchMouse_[i] = ImGui::IsItemActive();
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) switchLatched_[i] = !switchLatched_[i];
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(switchLatched_[i] ? "Latched on (right-click to release)" : "Hold to press; right-click to latch");
        ImGui::PopStyleColor();
        ImGui::PopID();
    }
}

void App::drawJoysticks() {
    ImGui::TextUnformatted("Joysticks (drag, or arrows/WASD; right-click a pad or Space/E to press)");
    for (int j = 0; j < 2; ++j) {
        if (j) ImGui::SameLine(0, 30);
        ImGui::BeginGroup();
        ImGui::PushID(j);
        const float s = 110.0f;
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("pad", ImVec2(s, s), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        const bool dragging = ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
        const bool pressed = ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Right);
        uint16_t x, y;
        {
            std::lock_guard lk(board_.mutex());
            auto& in = board_.inputs();
            if (dragging) {
                const ImVec2 m = ImGui::GetIO().MousePos;
                const float fx = std::clamp((m.x - p0.x) / s, 0.0f, 1.0f), fy = std::clamp((m.y - p0.y) / s, 0.0f, 1.0f);
                in.joyX[j] = static_cast<uint16_t>(fx * 0x7fff);
                in.joyY[j] = static_cast<uint16_t>(fy * 0x7fff);
            } else {   // centre, or pushed to the edge by the keyboard
                in.joyX[j] = static_cast<uint16_t>(0x3fff + keyJoy_[j][0] * 0x3fff + (keyJoy_[j][0] > 0));
                in.joyY[j] = static_cast<uint16_t>(0x3fff + keyJoy_[j][1] * 0x3fff + (keyJoy_[j][1] > 0));
            }
            in.joystickButtons[j] = pressed || keyJoyButton_[j];
            x = in.joyX[j]; y = in.joyY[j];
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 c(p0.x + s / 2, p0.y + s / 2);
        dl->AddCircleFilled(c, s / 2, IM_COL32(35, 37, 42, 255));
        dl->AddCircle(c, s / 2, IM_COL32(80, 80, 90, 255), 0, 2);
        const ImVec2 k(p0.x + s * x / 0x7fff, p0.y + s * y / 0x7fff);
        dl->AddCircleFilled(k, 14, pressed ? IM_COL32(230, 80, 60, 255) : IM_COL32(150, 150, 160, 255));
        ImGui::Text("J%d  X %04x  Y %04x", j + 1, x, y);
        ImGui::PopID();
        ImGui::EndGroup();
    }
}

// ----------------------------------------------------------- control side --

void App::drawControlPanel() {
    if (machine_) drawProgramBar();
    if (ImGui::BeginTabBar("tabs")) {
        if (machine_ && ImGui::BeginTabItem("CPU")) { drawDebugTab(); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("UART")) { drawUartTab(); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Sensors")) { drawSensorsTab(); ImGui::EndTabItem(); }
        if (ImGui::BeginTabItem("Devices")) { drawDevicesTab(); ImGui::EndTabItem(); }
        ImGui::EndTabBar();
    }
}

// ---------------------------------------------------------- loading programs --

#ifndef LABBOARD_SOURCE_DIR
#define LABBOARD_SOURCE_DIR ""
#endif

void App::requestLoad(std::string path) {
    std::lock_guard lk(pendingMutex_);
    pendingLoad_ = std::move(path);
}

void App::openFileDialog() {
    static const SDL_DialogFileFilter kFilters[] = {
        {"Programs (.s, .kmd, .bin)", "s;kmd;bin"},
        {"All files", "*"},
    };
    std::string start = programPath_.empty() ? std::string(LABBOARD_SOURCE_DIR) + "/programs/"
                                             : std::filesystem::path(programPath_).parent_path().string() + "/";
    // The callback may run on another thread: it only queues the path.
    SDL_ShowOpenFileDialog(
        [](void* self, const char* const* files, int) {
            if (files && files[0]) static_cast<App*>(self)->requestLoad(files[0]);
        },
        this, window_, kFilters, 2, start.c_str(), false);
}

void App::loadAndRun(const std::string& path) {
    namespace fs = std::filesystem;
    programPath_ = path;
    loadLog_.clear();
    std::string image = path;
    const std::string name = fs::path(path).filename().string();
    if (fs::path(path).extension() == ".s") {
        std::string log;
        if (!assembleSource(path, image, log)) {
            loadOk_ = false;
            loadMessage_ = name + ": assembly failed";
            loadLog_ = log;
            return;
        }
    }
    machine_->stop();
    const LoadResult r = machine_->loadProgramFile(image);
    loadOk_ = r.ok;
    if (!r.ok) { loadMessage_ = name + ": " + r.error; return; }
    machine_->run();
    loadMessage_ = "Running " + name + " (" + std::to_string(r.bytes) + " bytes)";
}

void App::drawProgramBar() {
    namespace fs = std::filesystem;
    if (bundled_.empty() && *LABBOARD_SOURCE_DIR) {   // find the bundled programs once
        std::error_code ec;
        for (const char* dir : {"programs", "examples"})
            for (const auto& e : fs::directory_iterator(fs::path(LABBOARD_SOURCE_DIR) / dir, ec))
                if (e.path().extension() == ".s" && e.path().filename() != "lib.s" && e.path().filename() != "font.s" &&
                    e.path().filename() != "synth_tables.s")
                    bundled_.push_back(e.path().string());
        std::sort(bundled_.begin(), bundled_.end());
        if (bundled_.empty()) bundled_.push_back("");   // don't look again
    }
    {
        std::string next;
        {
            std::lock_guard lk(pendingMutex_);
            next.swap(pendingLoad_);
        }
        if (!next.empty()) loadAndRun(next);
    }

    const ImGuiIO& io = ImGui::GetIO();
    const bool typing = io.WantTextInput;
    if (ImGui::Button("Open...") || (!typing && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false))) openFileDialog();
    ImGui::SetItemTooltip("Load a program (.s is assembled with riscasm first), reset the board and run it. Ctrl+O.\n"
                          "You can also drag a file onto the window.");
    ImGui::SameLine();
    ImGui::BeginDisabled(programPath_.empty());
    if (ImGui::Button("Reload") || (!programPath_.empty() && !typing && io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_R, false)))
        loadAndRun(programPath_);
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Assemble and load the same file again, e.g. after editing it. Ctrl+R.");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(170);
    if (ImGui::BeginCombo("##bundled", "Bundled programs")) {
        for (const auto& p : bundled_) {
            if (p.empty()) continue;
            const fs::path fp(p);
            const std::string label = fp.parent_path().filename().string() + "/" + fp.filename().string();
            if (ImGui::Selectable(label.c_str(), p == programPath_)) loadAndRun(p);
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (loadMessage_.empty())
        ImGui::TextDisabled("%s", programPath_.empty() ? "No program loaded" : fs::path(programPath_).filename().string().c_str());
    else if (loadOk_)
        ImGui::TextUnformatted(loadMessage_.c_str());
    else
        ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", loadMessage_.c_str());
    if (!loadLog_.empty()) {
        ImGui::BeginChild("asmlog", ImVec2(0, 90), ImGuiChildFlags_Borders);
        ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.6f, 1.0f), "%s", loadLog_.c_str());
        ImGui::EndChild();
    }
}

void App::drawDebugTab() {
    Machine& m = *machine_;
    const auto st = m.status();
    const bool running = st == ProcessorStatus::Running;
    if (ImGui::Button(running ? "Stop (Shift+F5)" : "Run (F5)")) { if (running) m.stop(); else m.run(); }
    ImGui::SameLine();
    ImGui::BeginDisabled(running);
    if (ImGui::Button("Step (F10)")) m.step(1);
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Reset")) m.resetCpu();
    ImGui::SameLine();
    if (ImGui::Button("Clear RAM")) ImGui::OpenPopup("clear_ram");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Zero all 64 KiB of RAM, including the loaded program");
    if (ImGui::BeginPopup("clear_ram")) {
        ImGui::TextUnformatted("Zero all of RAM? The program is erased too\n(reload it from Bennett or restart the window).");
        if (ImGui::Button("Clear")) { m.stop(); m.clearRam(); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    ImGui::Text("  %s   steps %llu", statusName(st), static_cast<unsigned long long>(m.stepsSinceReset()));

    ImGui::SetNextItemWidth(200);
    if (ImGui::Combo("Clock", &speedChoice_, [](void*, int i) { return kSpeeds[i].label; }, nullptr,
                     IM_ARRAYSIZE(kSpeeds)))
        m.setSpeedHz(kSpeeds[speedChoice_].hz);
    ImGui::SameLine();
    int cpi = static_cast<int>(m.cyclesPerInstruction());
    ImGui::SetNextItemWidth(100);
    if (ImGui::InputInt("cycles/instr", &cpi)) m.setCyclesPerInstruction(static_cast<uint32_t>(std::clamp(cpi, 1, 64)));
    ImGui::SetItemTooltip("Your core's CPI. Raise it if delay loops run faster than on the board.");
    ImGui::SameLine();
    bool course = m.cpu().courseSubset();
    if (ImGui::Checkbox("COMP22111 ISA only", &course)) m.cpu().setCourseSubset(course);
    ImGui::SetItemTooltip("Fault on instructions the course core lacks: byte/half loads and stores,\n"
                          "shift immediates, slt/slti, bltu/bgeu, mul/div, CSRs.");

    ImGui::Separator();
    const uint32_t pc = m.readRegister(32);
    const uint32_t insn = m.readMemory(pc, AccessSizeBytes::B4);
    ImGui::Text("PC  %08x    [%08x]   mcause %08x  mepc %08x", pc, insn, m.readCsr(0x342), m.readCsr(0x341));
    if (ImGui::BeginTable("regs", 4, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg)) {
        for (int row = 0; row < 8; ++row) {
            ImGui::TableNextRow();
            for (int col = 0; col < 4; ++col) {
                const int r = col * 8 + row;
                ImGui::TableSetColumnIndex(col);
                ImGui::Text("x%-2d %-4s %08x", r, kAbiNames[r], m.readRegister(static_cast<unsigned>(r)));
            }
        }
        ImGui::EndTable();
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Breakpoints (Bennett can set these too)");
    for (unsigned i = 0; i < Machine::kBreakpoints; ++i) {
        Breakpoint bp = m.breakpoint(i);
        ImGui::PushID(static_cast<int>(i));
        bool en = bp.active();
        if (ImGui::Checkbox("##en", &en)) m.setBreakpoint(i, en ? (bp.address & ~1u) : (bp.address | 1u));
        ImGui::SameLine();
        char buf[16];
        std::snprintf(buf, sizeof buf, "%08x", bp.address & ~1u);
        ImGui::SetNextItemWidth(110);
        if (ImGui::InputText("##addr", buf, sizeof buf, ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_EnterReturnsTrue)) {
            const uint32_t a = static_cast<uint32_t>(std::strtoul(buf, nullptr, 16)) & ~1u;
            m.setBreakpoint(i, en ? a : (a | 1u));
        }
        ImGui::PopID();
        if (i % 2 == 0) ImGui::SameLine(0, 30);
    }

    ImGui::Separator();
    static char memAddr[16] = "00000000";
    ImGui::SetNextItemWidth(110);
    ImGui::InputText("Memory at", memAddr, sizeof memAddr, ImGuiInputTextFlags_CharsHexadecimal);
    const uint32_t base = static_cast<uint32_t>(std::strtoul(memAddr, nullptr, 16)) & ~15u;
    for (uint32_t r = 0; r < 8; ++r) {
        const uint32_t a = base + r * 16;
        if (a >= 0x100000) {   // peripheral reads can have side effects (UART pops a byte)
            ImGui::Text("%08x  (peripheral space: not read here)", a);
            break;
        }
        ImGui::Text("%08x  %08x %08x %08x %08x", a, m.readMemory(a, AccessSizeBytes::B4), m.readMemory(a + 4, AccessSizeBytes::B4),
                    m.readMemory(a + 8, AccessSizeBytes::B4), m.readMemory(a + 12, AccessSizeBytes::B4));
    }
}

void App::drawUartTab() {
    if (ImGui::Button("Clear")) uartLog_.clear();
    ImGui::SameLine();
    ImGui::TextDisabled("Program output (UART 0x120000). Bennett's terminal sees the same bytes.");
    ImGui::BeginChild("uartlog", ImVec2(0, -ImGui::GetFrameHeightWithSpacing()), ImGuiChildFlags_Borders);
    ImGui::TextUnformatted(uartLog_.c_str(), uartLog_.c_str() + uartLog_.size());
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4) ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
    ImGui::SetNextItemWidth(-80);
    const bool send = ImGui::InputText("##in", uartInput_, sizeof uartInput_, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Send") || send) {
        std::lock_guard lk(board_.mutex());
        for (const char* p = uartInput_; *p; ++p) board_.uart().hostSend(static_cast<uint8_t>(*p));
        board_.uart().hostSend('\n');
        uartInput_[0] = 0;
        ImGui::SetKeyboardFocusHere(-1);
    }
}

void App::drawSensorsTab() {
    std::lock_guard lk(board_.mutex());
    auto& in = board_.inputs();
    ImGui::SliderFloat("Temperature (C)", &in.temperatureC, -20.0f, 60.0f, "%.3f");
    int light = in.light;
    if (ImGui::SliderInt("Light (LDR, 0-1023)", &light, 0, 1023)) in.light = static_cast<uint16_t>(light);
    ImGui::Checkbox("Magnet near Hall sensor", &in.magnetNear);
    ImGui::Separator();
    auto& rtc = board_.rtc();
    ImGui::Text("RTC  20%02x-%02x-%02x  %02x:%02x:%02x.%02x  (seeded from this PC's clock)", rtc.regs[7], rtc.regs[6], rtc.regs[5],
                rtc.regs[3] & 0x3f, rtc.regs[2], rtc.regs[1], rtc.regs[0]);
    ImGui::Separator();
    ImGui::TextUnformatted("Touch panel orientation (if your touch code reads rotated coordinates)");
    auto& t = board_.touch();
    ImGui::Checkbox("Swap X/Y", &t.swapXY); ImGui::SameLine();
    ImGui::Checkbox("Mirror X", &t.mirrorX); ImGui::SameLine();
    ImGui::Checkbox("Mirror Y", &t.mirrorY);
    ImGui::Text("Touch: %s  x=%u y=%u", in.touching ? "down" : "up", in.touchX, in.touchY);
}

void App::drawDevicesTab() {
    std::lock_guard lk(board_.mutex());
    if (ImGui::CollapsingHeader("Timers", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (int i = 0; i < 2; ++i) {
            Timer& t = board_.timer(i);
            const uint32_t c = t.counter();
            ImGui::Text("Timer %d @%06x  counter %10u  (%.3f s left)  %u Hz%s", i, i ? addr::Timer1 : addr::Timer0, c,
                        t.frequencyHz ? double(c) / t.frequencyHz : 0.0, t.frequencyHz, c ? "  counting" : "");
        }
    }
    if (ImGui::CollapsingHeader("GPIO", ImGuiTreeNodeFlags_DefaultOpen)) {
        Gpio& g = board_.gpio();
        const uint16_t pins = g.pins();
        ImGui::TextUnformatted("Pins: filled = high. Click an input pin to drive it from outside.");
        for (int port = 0; port < 2; ++port) {
            ImGui::Text("Port %c", port ? 'B' : 'A');
            for (int i = 0; i < 8; ++i) {
                const int bit = port * 8 + i;
                const bool input = (g.direction >> bit) & 1;
                const bool high = (pins >> bit) & 1;
                ImGui::SameLine();
                ImGui::PushID(bit);
                ImGui::PushStyleColor(ImGuiCol_Button, high ? ImVec4(0.9f, 0.75f, 0.2f, 1) : ImVec4(0.25f, 0.27f, 0.3f, 1));
                char label[8];
                std::snprintf(label, sizeof label, "%s%d", input ? "i" : "o", i);
                if (ImGui::Button(label, ImVec2(30, 0)) && input) g.external ^= static_cast<uint16_t>(1u << bit);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("bit %d, %s, %s", bit, input ? "input (click to toggle)" : "output (driven by the program)", high ? "high" : "low");
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
        }
    }
    if (ImGui::CollapsingHeader("UART / debug monitor")) {
        Uart& u = board_.uart();
        ImGui::Text("UART: RX overruns %llu, TX writes while busy %llu, %zu bytes queued from host",
                    static_cast<unsigned long long>(u.rxOverruns), static_cast<unsigned long long>(u.txDroppedWhileBusy), u.incoming.size());
        Debug& d = board_.debug();
        ImGui::Text("Debug: %llu instructions, processor %u kHz, %u instr/ms",
                    static_cast<unsigned long long>(d.instructions), d.processorKHz, d.instrPerMs);
    }
    if (ImGui::CollapsingHeader("LCD", ImGuiTreeNodeFlags_DefaultOpen)) {
        Lcd& l = board_.lcd();
        ImGui::Text("busy %d  sleeping %d  display on %d  RGB565 %d", l.busy.busy(), l.sleeping, l.displayOn, l.rgb565);
        ImGui::Text("rect (%u,%u)-(%u,%u) colour %04x", l.rectX1, l.rectY1, l.rectX2, l.rectY2, l.rectColour);
    }
    if (ImGui::CollapsingHeader("Buzzer / Audio")) {
        Buzzer& b = board_.buzzer();
        ImGui::Text("Buzzer: note %u  duration %u ms  playing %d", b.note, b.durationMs, b.playing);
        AudioDac& a = board_.audio();
        ImGui::Text("DAC: period %u ns (%.1f Hz)  amplitude %u  status %u  phase %u", a.period, a.period ? 1e9 / a.period : 0.0,
                    a.amplitude, a.status, a.phase);
        float plot[32];
        for (int i = 0; i < 32; ++i) plot[i] = a.table[i];
        ImGui::PlotLines("table", plot, 32, 0, nullptr, 0, 4095, ImVec2(0, 60));
    }
    if (ImGui::CollapsingHeader("LED matrix frame buffer")) {
        LedMatrix& lm = board_.ledMatrix();
        for (int r = 0; r < 8; ++r) {
            ImGui::Text("%02x %02x %02x %02x %02x %02x %02x %02x", lm.frame[r * 8], lm.frame[r * 8 + 1], lm.frame[r * 8 + 2],
                        lm.frame[r * 8 + 3], lm.frame[r * 8 + 4], lm.frame[r * 8 + 5], lm.frame[r * 8 + 6], lm.frame[r * 8 + 7]);
        }
        ImGui::TextDisabled("(what the program wrote; the LEDs show it after a flush)");
    }
    if (ImGui::CollapsingHeader("Memory map")) {
        for (const auto& r : board_.bus().regions())
            ImGui::Text("%06x - %06x  %.*s", r.base, r.base + r.size - 1, static_cast<int>(r.device->name().size()), r.device->name().data());
    }
}

void App::drawStatusBar() {
    std::string link;
    {
        std::lock_guard lk(status_.mutex);
        link = status_.link;
    }
    ImGui::Text("Bennett: %s   (%llu commands)", link.c_str(), static_cast<unsigned long long>(status_.bennettCommands.load()));
    uint64_t undecoded; uint32_t lastUndecoded;
    {
        std::lock_guard lk(board_.mutex());
        undecoded = board_.undecodedCount; lastUndecoded = board_.lastUndecoded;
    }
    if (undecoded) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1, 0.7f, 0.2f, 1), "   %llu accesses to unmapped addresses (last %08x)",
                           static_cast<unsigned long long>(undecoded), lastUndecoded);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Nothing is decoded there, so the board ignores stores and loads read 0.");
    }
    if (machine_) {
        ImGui::SameLine(ImGui::GetWindowWidth() - 300);
        ImGui::Text("CPU: %s", statusName(machine_->status()));
    }
}

} // namespace labboard
