# ACS Lab Board emulator

A desktop emulator of the COMP22111 ACS FPGA lab board: an RV32IM core plus every peripheral from the 2026 *ACS Lab Board Peripheral Reference*, drawn with SDL3 and Dear ImGui. Bennett can drive it exactly like the real board (load, run, step, breakpoints, registers, memory, terminal), or you can attach your own CPU emulator through a small C API.

![Demo program running](docs/screenshots/demo.png)

## Building

Needs CMake 3.24+, a C++20 compiler and SDL3 (`libsdl3-dev`). Dear ImGui is downloaded by CMake.

```bash
cmake -S . -B build -G Ninja
ninja -C build -j3
./build/labboard_tests
```

Builds are capped at 3 parallel jobs (job pools in `CMakeLists.txt`) to keep memory use down.

## Running

```bash
./build/labboard --run examples/board_test.kmd   # open the board and run a program
./build/labboard                                 # empty board, waiting for Bennett
```

| Option | Meaning |
|---|---|
| `prog.s` / `prog.kmd` / `prog.bin` | Load a program at address 0: a `.s` is assembled with Bennett's riscasm first (or `$RISCASM`), a `.kmd` listing or a raw binary is loaded as is |
| `--run` | Start running straight away |
| `--speed HZ` | Emulated clock, default 50000000; `0` = as fast as possible |
| `--cpi N` | Clock cycles per instruction, default 1 |
| `--course-isa` | Fault on instructions the COMP22111 core lacks (also `LABBOARD_COURSE_ISA=1`, or the CPU tab checkbox) |
| `--headless` | No window |
| `--stdio` | Speak Bennett's protocol on stdin/stdout |
| `--pty` | Expose a fake serial port at `~/.local/share/labboard/ttyLABBOARD` |
| `--screenshot FILE` | Save a BMP of the window after 2 s |

The timers count down in real (wall-clock) time at the rate they report, independent of `--speed`. Everything else runs on the emulated 50 MHz clock, which is paced to real time.

## Using it with Bennett

Start Bennett with the launcher instead of `start_bennett_151`:

```bash
scripts/bennett-labboard.sh
```

Bennett's "RISC-V Emulator" target runs `./Utils/linux/riscv/riscvemu`. The script builds a folder of symlinks to `/opt/bennett/bin` in `~/.local/share/labboard/bennett` where only `riscvemu` is replaced by `build/riscvemu-shim`, and starts Bennett from there. `/opt/bennett` itself is never changed.

- If a board window is open, Bennett drives that window (over `$XDG_RUNTIME_DIR/labboard.sock`).
- Otherwise the shim starts a board window of its own, which closes with Bennett.
- When Bennett connects the CPU is stopped, ready for it to load a program. A second Bennett takes the board over from the first.
- Bennett's traffic is logged to `$XDG_RUNTIME_DIR/labboard-bennett.log` (one line per read, `B>` to the board, `<B` back).

## Controls

| Board part | How |
|---|---|
| LCD touch screen | Click or drag on the LCD |
| SW1–SW8 (push buttons) | Hold with the mouse, or hold keys 1–8; right-click latches one down |
| Joysticks | Drag the knob (springs back); right-click the pad to press its button. Keyboard: arrows + Space = joystick 1, WASD + E = joystick 2 |
| Sensors (temperature, light, magnet) | Sensors tab |
| GPIO input pins | Devices tab: click an input pin to drive it high or low |
| UART | UART tab: output console and an input line |
| Load a program | **Open...** (Ctrl+O), drag a file onto the window, or pick one from **Bundled programs** (everything in `programs/` and `examples/`). A `.s` is assembled first; the board is reset, RAM cleared, and the program runs. **Reload** (Ctrl+R) does it again after you edit the file; assembler errors appear under the buttons |
| Run / stop / step | F5 / Shift+F5 / F10, or the CPU tab |
| Clear RAM | CPU tab (asks first; a reset never clears RAM, like the board) |

The status bar shows the Bennett link and warns about accesses to unmapped addresses (the board ignores those: stores are dropped, loads read 0).

## Peripherals

| Address | Device | Notes |
|---|---|---|
| `0x000000` | RAM | 64 KiB, repeated across the 1 MiB window |
| `0x100000`, `0x110000` | Timer 0 / 1 | Write a count to 0x0 to start a countdown; 0x4 reads the rate (1 MHz) |
| `0x120000` | UART | 0x0 TX ready, 0x4 TX data, 0x8 RX status (cleared by reading), 0xC RX data; 115200 baud, no FIFO |
| `0x130000` | LED matrix | 64-entry frame buffer at 0x100, write 1 to 0x0 to flush |
| `0x140000` | Touch controller | FT6x06 registers at 0x100 + 4·R |
| `0x150000` | GPIO | 16 pins: data, direction, input, set, clear |
| `0x160000` | Debug / stall monitor | Clock constants, instruction counts, longest stalls |
| `0x180000` | Haptic motor | |
| `0x190000` | Switches / blue LEDs | Three blue LEDs at 0x4 bits 0–2 |
| `0x1A0000` | DS1388 RTC | BCD registers, seeded from the PC's clock |
| `0x1B0000` | Audio DAC | 32-sample table, period, amplitude, phase |
| `0x1C0000` | Joystick ADC | X1, Y1, X2, Y2 |
| `0x1D0000` | Piezo buzzer | Note 1–85, duration in ms |
| `0x1E0000` | Sensors | Temperature, LDR, Hall effect |
| `0x200000` | LCD (ILI9341) | Portrait 240×320 RGB565, rectangle engine, framestore at 0x100 |

Slow devices keep their real busy times (I2C and SPI transfers), so a program that forgets to wait for a status register goes wrong here the same way it would on the board.

Two values are not in the spec and are guesses: the timer rate at 0x4, and the touch panel's orientation (the Sensors tab can swap or mirror the touch axes).

## Examples

- `examples/board_test.s`: uses every peripheral (switches, LEDs, haptic, buzzer, DAC, joystick, touch, GPIO, UART echo, sensors, RTC and debug readouts).
- `examples/demo.s`: a short LCD, LED matrix and UART demo.
- [`programs/`](programs/README.md): a DAC synthesizer, snake, pong and 2048, written only with the COMP22111 core's instructions.

Assemble with Bennett's assembler:

```bash
/opt/bennett/bin/Utils/linux/riscv/riscasm -lk examples/board_test.kmd examples/board_test.s
```

## Attaching your own CPU emulator

`liblabboard_c.so` exposes the board without the built-in CPU (`include/labboard/labboard.h`). Your emulator owns the CPU; the board owns RAM, the peripherals and the window.

```c
lb_board* b = lb_create();
load_program(b);                         // lb_write each word, e.g. from a .kmd
lb_gui_start(b);                         // optional: the board window, on its own thread
uint8_t* ram = lb_ram(b);                // optional fast path for 0x00000-0xFFFFF
for (;;) {
    lb_begin(b);                         // optional: hold the board for a short batch
    for (int i = 0; i < 250; ++i) {
        /* fetch from ram, execute; peripheral loads/stores: */
        lb_read(b, addr, size, &value);
        lb_write(b, addr, size, value);
    }
    lb_tick(b, 250 + lb_take_stall(b));  // board time: your clocks plus device stalls
    lb_end(b);
    lb_instructions(b, retired);         // debug monitor counters
    n = lb_uart_read(b, buf, sizeof buf);// program output (also shown in the window)
    /* sleep to stay at 50 MHz */
}
```

[`examples/external_cpu/minirv.c`](examples/external_cpu/minirv.c) is a complete example: a separate RV32IM interpreter in under 300 lines of plain C that uses nothing but this API. It runs `board_test` at the board's 50 MHz with the window open.

```bash
./build/minirv examples/board_test.kmd                              # with the board window
./build/minirv examples/board_test.kmd --no-window --max-seconds 5  # terminal only; typed lines go to the UART
```

To build against the library from your own project:

```bash
gcc -O2 -Ipath/to/labboard-emulator/include my_cpu.c -Lpath/to/build -llabboard_c -Wl,-rpath,path/to/build
```

## Layout

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the classes, threads and the Bennett protocol details.
