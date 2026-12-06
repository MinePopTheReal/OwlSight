cmake_minimum_required(VERSION 3.25)

project(BigBrother
    VERSION 2.0.0
    DESCRIPTION "Face-tracking robot arm"
    LANGUAGES CXX
)

# --- Global C++ settings -----------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Generates build/compile_commands.json, used by editors (clangd) for
# autocompletion and diagnostics.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Default to an optimized build when no type is given on the command line.
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# --- Dependencies ------------------------------------------------------------
find_package(OpenCV 4 REQUIRED COMPONENTS core imgproc imgcodecs objdetect dnn highgui)

# libcamera ships no CMake package, only a pkg-config file (libcamera.pc).
# pkg-config is a small tool that answers "which compiler/linker flags does
# this library need?"; CMake can ask it and wrap the answer in a target.
# The system thread library (pthread on Linux), for std::thread/std::jthread.
find_package(Threads REQUIRED)

find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBCAMERA REQUIRED IMPORTED_TARGET libcamera)

# toml++: Debian ships it as a compiled shared library with a CMake package,
# which provides the target tomlplusplus::tomlplusplus.
find_package(tomlplusplus REQUIRED)

# --- Hardware library --------------------------------------------------------
# A static library: compiled once, then linked into every executable that
# needs it (the main program and the test tools).
add_library(bigbrother_hardware STATIC
    src/hardware/i2c_device.cpp
    src/hardware/pca9685.cpp
    src/hardware/servo.cpp
)

# PUBLIC: anyone linking this library also gets src/ in its include path,
# so they can write #include "hardware/servo.hpp".
target_include_directories(bigbrother_hardware PUBLIC src)
target_compile_options(bigbrother_hardware PRIVATE -Wall -Wextra -Wpedantic)

# --- Vision library ----------------------------------------------------------
add_library(bigbrother_vision STATIC
    src/vision/camera.cpp
    src/vision/face_detector.cpp
    src/vision/face_tracker.cpp
)

target_include_directories(bigbrother_vision PUBLIC src)
# PUBLIC OpenCV: the headers use cv::Mat and cv::FaceDetectorYN, so users need OpenCV too.
# PRIVATE libcamera: only camera.cpp includes libcamera headers (the header
# just forward-declares its types), so users do not need it.
target_link_libraries(bigbrother_vision
    PUBLIC ${OpenCV_LIBS}
    PRIVATE PkgConfig::LIBCAMERA Threads::Threads
)
target_compile_options(bigbrother_vision PRIVATE -Wall -Wextra -Wpedantic)

# --- Control library ---------------------------------------------------------
# Pure computation (no hardware): only needs OpenCV's core types.
add_library(bigbrother_control STATIC
    src/control/controller.cpp
)

target_include_directories(bigbrother_control PUBLIC src)
target_link_libraries(bigbrother_control PUBLIC ${OpenCV_LIBS})
target_compile_options(bigbrother_control PRIVATE -Wall -Wextra -Wpedantic)

# --- Display library ---------------------------------------------------------
# Optional image display (X11 window through `ssh -X`, or MJPEG web stream)
# and overlay drawing.
add_library(bigbrother_display STATIC
    src/display/mjpeg_display.cpp
    src/display/overlay.cpp
    src/display/window_display.cpp
)

target_include_directories(bigbrother_display PUBLIC src)
# PUBLIC vision: overlay.hpp uses the Face structure.
target_link_libraries(bigbrother_display
    PUBLIC bigbrother_vision ${OpenCV_LIBS}
    PRIVATE Threads::Threads
)
target_compile_options(bigbrother_display PRIVATE -Wall -Wextra -Wpedantic)

# --- Config library ----------------------------------------------------------
# Reads the TOML file into the modules' config structures.
add_library(bigbrother_config STATIC
    src/config/config.cpp
)

target_include_directories(bigbrother_config PUBLIC src)
# PUBLIC: config.hpp includes the other modules' headers (their structures).
# PRIVATE toml++: only config.cpp knows about TOML.
target_link_libraries(bigbrother_config
    PUBLIC bigbrother_hardware bigbrother_vision bigbrother_control bigbrother_display
    PRIVATE tomlplusplus::tomlplusplus
)
target_compile_options(bigbrother_config PRIVATE -Wall -Wextra -Wpedantic)

# --- Main executable ---------------------------------------------------------
add_executable(bigbrother
    src/main.cpp
)

target_link_libraries(bigbrother PRIVATE bigbrother_config)
target_compile_options(bigbrother PRIVATE -Wall -Wextra -Wpedantic)

# --- Test tools --------------------------------------------------------------
add_executable(servo_test tools/servo_test.cpp)
target_link_libraries(servo_test PRIVATE bigbrother_config)
target_compile_options(servo_test PRIVATE -Wall -Wextra -Wpedantic)

add_executable(servo_calibrate tools/servo_calibrate.cpp)
target_link_libraries(servo_calibrate PRIVATE bigbrother_hardware)
target_compile_options(servo_calibrate PRIVATE -Wall -Wextra -Wpedantic)

add_executable(camera_test tools/camera_test.cpp)
target_link_libraries(camera_test PRIVATE bigbrother_vision)
target_compile_options(camera_test PRIVATE -Wall -Wextra -Wpedantic)

add_executable(face_test tools/face_test.cpp)
target_link_libraries(face_test PRIVATE bigbrother_display)
target_compile_options(face_test PRIVATE -Wall -Wextra -Wpedantic)
