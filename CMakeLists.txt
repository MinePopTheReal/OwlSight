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
find_package(OpenCV 4 REQUIRED COMPONENTS core imgproc objdetect dnn)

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

# --- Main executable ---------------------------------------------------------
add_executable(bigbrother
    src/main.cpp
)

target_link_libraries(bigbrother PRIVATE ${OpenCV_LIBS})
target_compile_options(bigbrother PRIVATE -Wall -Wextra -Wpedantic)

# --- Test tools --------------------------------------------------------------
add_executable(servo_test tools/servo_test.cpp)
target_link_libraries(servo_test PRIVATE bigbrother_hardware)
target_compile_options(servo_test PRIVATE -Wall -Wextra -Wpedantic)

add_executable(servo_calibrate tools/servo_calibrate.cpp)
target_link_libraries(servo_calibrate PRIVATE bigbrother_hardware)
target_compile_options(servo_calibrate PRIVATE -Wall -Wextra -Wpedantic)
