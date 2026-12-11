#pragma once
// SDL3 window + Dear ImGui frame loop. Owns nothing emulated: it reads the
// Board (under its mutex) once per frame to draw, and writes BoardInputs when
// you click things.

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

struct SDL_Window;
struct SDL_Renderer;
struct SDL_Texture;

namespace labboard {

class Board;
class Machine;
class AudioOut;

// Filled in by whoever owns the Bennett link, shown in the status bar.
struct AppStatus {
    std::mutex mutex;
    std::string link = "no Bennett connection";
    std::atomic<uint64_t> bennettCommands{0};
    std::atomic<bool> quitRequested{false};   // e.g. Bennett closed our stdin
};

class App {
public:
    // `machine` may be null: then another emulator owns the CPU (C API) and
    // the run controls / register view are hidden.
    App(Board& board, Machine* machine, AppStatus& status);
    ~App();

    bool init(const char* title);  // create window, renderer, ImGui context, audio
    int run();                     // frame loop until the window closes
    void requestClose() { status_.quitRequested = true; }
    // Save a BMP of the window after `afterSeconds` (used for docs and checks).
    void screenshotTo(std::string path, double afterSeconds) { shotPath_ = std::move(path); shotAt_ = afterSeconds; }
    // The program given on the command line, so Reload knows what to reload.
    void setProgramPath(std::string path) { programPath_ = std::move(path); }
    // Queue a file to load and run (any thread: the file dialog calls this).
    void requestLoad(std::string path);

private:
    void frame();                  // one ImGui frame: all panels
    void handleKeyboard();         // keys 1-8 hold switches, F5 run, F10 step, Shift+F5 stop
    void drawBoardPanel();         // left column: LCD, LED matrix, LEDs, switches, joysticks
    void drawLcd();                // 320x240 texture, click/drag = touch input
    void drawLedMatrix();          // 8x8 coloured circles from LedMatrix::shown
    void drawIndicators();         // blue LED, haptic motor, buzzer and DAC activity
    void drawSwitches();           // SW1-SW8 (click = toggle, keys 1-8 = hold)
    void drawJoysticks();          // two drag pads -> ADC values, plus their buttons
    void drawControlPanel();       // right column: program bar + tabs below
    void drawProgramBar();         // Open / Reload / bundled programs, load status
    void openFileDialog();         // SDL's native open dialog -> requestLoad
    void loadAndRun(const std::string& path);   // assemble a .s if needed, load, run
    void drawDebugTab();           // run/step/stop/reset, speed, PC + registers, breakpoints
    void drawUartTab();            // scrollback of UART TX, input line -> UART RX
    void drawSensorsTab();         // temperature / light sliders, magnet, RTC readout, touch orientation
    void drawDevicesTab();         // raw register view of every peripheral
    void drawStatusBar();          // Bennett link, status, speed
    void uploadLcdTexture();       // RGB565 -> texture, only when the frame changed

    Board& board_;
    Machine* machine_;
    AppStatus& status_;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* lcdTexture_ = nullptr;
    uint64_t lcdVersionShown_ = ~0ull;
    AudioOut* audio_ = nullptr;
    std::string uartLog_;
    char uartInput_[128] = {};
    bool switchLatched_[8] = {};   // latched by right-click
    bool switchHeld_[8] = {};      // held by keyboard
    int keyJoy_[2][2] = {};        // joystick pushed by keys: [stick][x/y] = -1, 0, +1
    bool keyJoyButton_[2] = {};    // joystick button held by a key
    bool switchMouse_[8] = {};    // held down with the mouse this frame (momentary, like the real keys)
    float lcdScale_ = 2.0f;
    int speedChoice_ = 1;          // index into the speed combo
    std::string programPath_;      // last program loaded (.s, .kmd or .bin)
    std::string loadMessage_;      // shown beside the buttons
    std::string loadLog_;          // riscasm output when assembling failed
    bool loadOk_ = true;
    std::mutex pendingMutex_;
    std::string pendingLoad_;      // set by requestLoad, handled next frame
    std::vector<std::string> bundled_;   // programs/*.s and examples/*.s in the source tree
    std::string shotPath_;
    double shotAt_ = 0;
    uint64_t frames_ = 0;
};

} // namespace labboard
