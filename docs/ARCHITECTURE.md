# Lab board emulator: architecture

A desktop emulator of the ACS lab board (COMP22111). It has the same memory
map and peripherals, shows them in a window, and can be driven by **Bennett**
(unchanged) or by **your own RISC-V emulator**.

```
             Bennett                              your emulator
   (bennett-labboard.sh launches it)                  │
                │ stdin/stdout or socket              │ C++ (ICpu / Board)
                ▼                                     │ or C (labboard.h)
        ┌──────────────┐   run/step/stop,   ┌─────────▼────┐
        │ProtocolServer│──► mem/reg access ─►│   Machine    │  emulation thread,
        └──────────────┘                    │ (run control)│  breakpoints, status
                                            └──┬────────┬──┘
                                     step()    │        │ read/write
                                     ┌─────────▼─┐   ┌──▼──────────────────────┐
                                     │  ICpu     │──►│ Board = Bus + devices    │
                                     │ (Rv32Core)│   │ RAM Timer UART LEDmatrix │
                                     └───────────┘   │ LCD Touch GPIO Debug RTC │
                                                     │ Joystick Buzzer Sensors… │
                                                     └──────────▲───────────────┘
                                                                │ draws / clicks
                                                         ┌──────┴─────┐
                                                         │ App (SDL3 +│
                                                         │  Dear ImGui)│
                                                         └────────────┘
```

## Folders

| Folder | What lives there | Depends on |
|---|---|---|
| `src/core` | `Peripheral` base class, `Bus` (address decode), `Board` (wires every device at its address), `BoardIo` (human inputs) | nothing |
| `src/periph` | One class per device, grouped into three files | core |
| `src/cpu` | `ICpu` interface and the built-in `Rv32Core` (RV32IM + CSRs) | core |
| `src/host` | `Machine` (run control thread), `ProtocolServer` (Bennett protocol), `Transport` (stdio / pty / unix socket) | core, cpu |
| `src/ui` | `App` (SDL3 + ImGui window), `AudioOut` (buzzer + DAC sound) | core, host |
| `include/labboard` | `labboard.h`, the C API for other emulators | core, ui |
| `tools` | `riscvemu-shim`: stands in for Bennett's `riscvemu` and forwards to the board window | none |
| `scripts` | `bennett-labboard.sh`: builds a symlinked copy of Bennett that uses the shim | none |
| `tests` | Protocol tests (byte sequences checked against Bennett's own code, which is big-endian; the firmware gtest suite assumes little-endian and does not match Bennett), peripheral and CPU tests | everything but ui |

The layering is the main design choice. `core` + `periph` know nothing about
CPUs, Bennett or windows. That is what lets a different emulator reuse them.

## Classes and planned functions

### core
- **`Peripheral`**: base of every device, the C++ form of the Verilog `cs/rd/wr/address/wr_data/rd_data` ports.
  - `read(offset, size)` / `write(offset, value, size)`: register access. The offset is relative to the device, because the Bus has already decoded it.
  - `tick(cycles)`: advance emulated time, so "busy" I2C/SPI operations finish. (Timers are the exception: they count down on the host wall clock, see below.)
  - `reset()`: return to power-on state.
- **`Bus`**: the `RISCV_memory_decoder.sv` equivalent.
  - `attach(device, base, size)`: map a device window.
  - `read/write(address, size)`: decode (25-bit, same aliasing as hardware) and forward. Returns `ok=false` when nothing is mapped, which the CPU turns into an access fault.
  - `tick`, `reset`: fan out to every device.
  - `regionFor(address)`: label addresses in the debug UI.
- **`Board`**: owns RAM and every peripheral, and attaches them at the documented bases.
  - `read/write/tick/reset`: the whole surface another emulator needs.
  - `inputs()`: switches, joystick, touch and sensors as set by the UI.
  - `mutex()`: one lock. The emulation thread holds it per instruction batch, and the UI holds it per frame.

### periph
- `SimpleDevices.h`: `Ram` (64 KiB aliased), `Timer` x2 (2026 spec countdown: write a non-zero count to 0x0, it counts down to 0 in real time at the rate 0x4 reports, 1 MHz by default), `Uart` (2026 layout: 0x0 TX ready, 0x4 TX data, 0x8 RX status cleared on read, 0xC RX data; single-byte registers at 115200 baud, overruns counted), `Haptic`, `Switches` (SW1-8 push buttons, joystick buttons, three blue LEDs), `Joystick` (4 ADC channels), `Sensors` (temp/LDR/Hall encodings; temp and LDR reads stall like I2C), `Gpio` (16 pins, direction/set/clear), `Debug` (stall monitor: clock constants, instruction counts, longest stall per slot).
- `DisplayDevices.h`: `LedMatrix` (frame buffer + flush; the LEDs change only when a flush completes, like the real Grove matrix), `Lcd` (portrait 240x320 RGB565 framestore, rows of 240 as in the spec; init commands, rectangle engine, busy status; pixel accesses while busy stall until idle), `LcdTouch` (FT6x06 registers synthesised from mouse input).
- `SoundAndI2c.h`: `Buzzer` (note 1..85, duration countdown, note 0 stops), `AudioDac` (32-sample table, period, amplitude, phase, data round-trip register), `Rtc` (DS1388 BCD registers seeded from PC time; a second write while one is pending stalls).

Each device keeps the hardware's **busy delays** (I2C/SPI transfer time). A program that forgets to poll a status register then fails in the emulator the same way it would on the board.

### cpu
- **`ICpu`**: `reset(pc)`, `step()`, `reg/setReg`, `pc/setPc`, `csr/setCsr`. **This is the plug-in point for your own emulator.**
- **`Rv32Core`**: written from the RISC-V spec, not from any coursework Verilog. `step()` fetches and decodes, then calls `execOp` (R-type), `execOpImm`, `execLoad`, `execStore`, `execBranch` or `execSystem` (ecall/ebreak/mret/csr*). `trap()` vectors to `mtvec`, or reports the event if no handler is installed.

### host
- **`Machine`**: plays the MicroBlaze `SubSystem`.
  - `run`, `step(n)`, `stop`, `resetCpu`, `status`, `stepsSinceReset`.
  - `read/writeMemory`, `read/writeRegister` (index 32 = PC), `read/writeCsr`: thread-safe debugger access.
  - `setBreakpoint/breakpoint`: 4 breakpoints. Bit 0 set means disabled, as in the firmware.
  - `setSpeedHz`: throttle to 50 MHz (default), or 0 for flat out.
  - `threadMain`: executes batches of about 1000 instructions under the board lock. It checks breakpoints, ticks peripherals and sleeps to keep real time.
- **`ProtocolServer`**: `serve()` reads command bytes and dispatches to `handleRun`, `handleStatus`, `handleMemRead/Write` (memory, register and CSR spaces), `handleBreakpointsRead/Set` and `handleFeatures`. The **Emulator** dialect copies Bennett's bundled `riscvemu` byte for byte (verified by probing it). The **Firmware** dialect copies the MicroBlaze firmware.
- **`Transport`** / `FdTransport`: `readExact`, `writeAll`. Factories: `makeStdioTransport`, `makePtyTransport(link)` and `SocketListener::accept`.

### ui
- **`App`**: `init`, `run`, `frame`, and one `draw…` per panel: board, LED matrix, LCD (click = touch), switches/LEDs, joysticks, sensors/RTC, UART console, debug (run controls + registers).
- **`AudioOut`**: `open` and `pump`. It mixes the buzzer tone and the DAC waveform into an SDL audio stream.

## How Bennett connects

Bennett's RISC-V module has two back ends:
1. **"RISC-V Emulator"**: it runs `./Utils/linux/riscv/riscvemu` and speaks the protocol over the child's stdin and stdout.
2. **"RISC-V Lab Board (Serial)"**: it opens `/dev/serial/by-id/usb-Xilinx_labboard…-if01-port0`.

Route 1 needs no root access. `scripts/bennett-labboard.sh` makes `~/.local/share/labboard/bennett/`, a symlink copy of `/opt/bennett/bin` in which `riscvemu` is our `riscvemu-shim`. The shim connects stdin and stdout to the board window's socket if one is open, and otherwise starts `labboard --stdio` with its own window. `/opt/bennett` is never modified.

Route 2 (`labboard --pty`) creates a pseudo-terminal that behaves like the board's serial port. Bennett only looks in `/dev/serial/by-id`, so this route needs a one-off root symlink. It is mainly for other serial tools.

## Threads

- **UI thread** (main): SDL events and drawing. It locks the board per frame.
- **Emulation thread** (`Machine`): runs the CPU and locks the board per batch.
- **Link thread**: `ProtocolServer::serve()` blocks on the transport and calls `Machine`, which is thread-safe.

## Spec source

Register behaviour follows the 2026 ACS Lab Board Peripheral Reference (Canvas PDF). Where it is silent, the course Verilog is used. Known gaps: the timer frequency at 0x4 is not given in the spec (the emulator reports 1 MHz), and the debug monitor's watchdog never fires because emulated I2C buses never hang.
