cmake_minimum_required(VERSION 3.24)
project(labboard-emulator LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(LABBOARD_GUI "Build the SDL3 + Dear ImGui window" ON)
option(LABBOARD_TESTS "Build the tests" ON)

# Cap parallel compiles: an uncapped Ninja build runs nproc+2 compilers at
# once, which on a 16-thread / 16 GB machine can exhaust memory.
set(LABBOARD_MAX_JOBS 3 CACHE STRING "Maximum parallel compile/link jobs")
set_property(GLOBAL PROPERTY JOB_POOLS compile_pool=${LABBOARD_MAX_JOBS} link_pool=1)
set(CMAKE_JOB_POOL_COMPILE compile_pool)
set(CMAKE_JOB_POOL_LINK link_pool)

include(FetchContent)

# ---- emulation core: no GUI dependencies ----------------------------------
add_library(labboard_core STATIC
  src/core/Bus.cpp
  src/core/Board.cpp
  src/periph/SimpleDevices.cpp
  src/periph/DisplayDevices.cpp
  src/periph/SoundAndI2c.cpp
  src/cpu/Rv32Core.cpp
  src/host/Machine.cpp
  src/host/ProtocolServer.cpp
  src/host/Transport.cpp
  src/host/ProgramLoader.cpp
)
target_include_directories(labboard_core PUBLIC src include)
target_compile_options(labboard_core PRIVATE -Wall -Wextra)
find_package(Threads REQUIRED)
target_link_libraries(labboard_core PUBLIC Threads::Threads)

# ---- shim Bennett launches in place of its riscvemu ------------------------
add_executable(riscvemu-shim tools/riscvemu_shim.cpp)
target_compile_options(riscvemu-shim PRIVATE -Wall -Wextra)

# ---- GUI ------------------------------------------------------------------
if(LABBOARD_GUI)
  find_package(SDL3 REQUIRED CONFIG)

  FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.92.9
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(imgui)

  add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp)
  target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
  target_link_libraries(imgui PUBLIC SDL3::SDL3)

  add_library(labboard_ui STATIC src/ui/App.cpp src/ui/AudioOut.cpp)
  target_link_libraries(labboard_ui PUBLIC labboard_core imgui)
  # Where the Open dialog starts and the bundled programs list looks.
  target_compile_definitions(labboard_ui PRIVATE LABBOARD_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

  add_executable(labboard src/main.cpp)
  target_link_libraries(labboard PRIVATE labboard_ui)
  target_compile_options(labboard PRIVATE -Wall -Wextra)
  # The shim starts this binary when no board window is open yet.
  target_compile_definitions(riscvemu-shim PRIVATE LABBOARD_EXE="$<TARGET_FILE:labboard>")

  # C API as a shared library for other emulators (C, Rust, Python ctypes...)
  add_library(labboard_c SHARED src/capi/labboard_c.cpp src/ui/App.cpp src/ui/AudioOut.cpp)
  target_link_libraries(labboard_c PRIVATE labboard_core imgui)
  target_compile_definitions(labboard_c PRIVATE LABBOARD_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  set_target_properties(labboard_c PROPERTIES POSITION_INDEPENDENT_CODE ON)
  set_target_properties(labboard_core imgui PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_include_directories(labboard_c PUBLIC include)

  # Example of "your own emulator": a separate RV32IM interpreter in plain C
  # that uses the board only through the C API.
  add_executable(minirv examples/external_cpu/minirv.c)
  target_link_libraries(minirv PRIVATE labboard_c)
  target_compile_options(minirv PRIVATE -Wall -Wextra)
endif()

# ---- tests ----------------------------------------------------------------
if(LABBOARD_TESTS)
  enable_testing()
  add_executable(labboard_tests tests/main.cpp tests/test_cpu.cpp tests/test_periph.cpp tests/test_protocol.cpp)
  target_link_libraries(labboard_tests PRIVATE labboard_core)
  add_test(NAME labboard_tests COMMAND labboard_tests)
  target_compile_definitions(labboard_tests PRIVATE RISCASM="/opt/bennett/bin/Utils/linux/riscv/riscasm")
endif()
