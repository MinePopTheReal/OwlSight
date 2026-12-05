#pragma once

#include "control/controller.hpp"
#include "display/display.hpp"
#include "hardware/servo.hpp"
#include "vision/camera.hpp"
#include "vision/face_detector.hpp"
#include "vision/face_tracker.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace bigbrother {

struct HardwareConfig {
    std::string i2cBus = "/dev/i2c-1";
    std::uint8_t pca9685Address = 0x40;
};

// Every setting of the application, gathered from the existing modules'
// config structures. Only this module knows about TOML: the other modules
// just receive their own structure.
struct AppConfig {
    HardwareConfig hardware;
    ServoConfig pan;  // required in the file: no safe default exists
    ServoConfig tilt; // idem
    CameraConfig camera;
    FaceDetectorConfig detector;
    FaceTrackerConfig tracker;
    ControllerConfig controller;
    DisplayConfig display; // used only with --display
};

struct LoadedConfig {
    AppConfig config;
    // Non-fatal problems (unknown keys, probably typos), with line numbers.
    std::vector<std::string> warnings;
};

inline constexpr const char* kDefaultConfigPath = "config/bigbrother.toml";

// Reads a TOML configuration file once.
//   - missing key           -> default value of the code (servos: error)
//   - unknown key / section -> warning
//   - wrong type, bad value -> std::runtime_error naming the file and line
[[nodiscard]] LoadedConfig loadConfig(const std::string& path);

} // namespace bigbrother
