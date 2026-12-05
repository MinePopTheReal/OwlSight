#pragma once

#include "hardware/pca9685.hpp"

namespace bigbrother {

// Calibration of one servo, as measured with tools/servo_calibrate.
//
// Angles are "logical": 0 deg = camera looking straight ahead, positive =
// right (pan) or up (tilt), negative = left or down. The calibration hides
// how the servo is physically mounted.
struct ServoConfig {
    int channel = 0;

    // Pulse width that points the camera straight ahead (logical 0 deg).
    double centerPulseUs = 1500.0;

    // How many microseconds of pulse make one degree of rotation.
    // Default: 2000 us (500-2500 us) over 180 deg, measured on the Miuzei
    // servos during calibration.
    double usPerDegree = 2000.0 / 180.0;

    // true when a positive logical angle needs a SHORTER pulse
    // (depends on which way the servo is mounted).
    bool inverted = false;

    // Allowed travel in logical degrees (left/down, right/up).
    // Requests outside are clamped (saturation).
    double minAngleDeg = -90.0;
    double maxAngleDeg = 90.0;
};

// A hobby servo on one PCA9685 channel, driven in logical degrees.
// The Pca9685 passed to the constructor MUST outlive this object.
// Checks that a calibration is usable (channel, travel containing 0, pulses
// within the safe range); throws std::invalid_argument otherwise. Called by
// the Servo constructor, and by the config loader so that a bad file is
// caught even in --dry-run mode, where no Servo is created.
void validateServoConfig(const ServoConfig& config);

class Servo {
public:
    // Absolute safety bounds for any pulse sent to a servo.
    static constexpr double kMinSafePulseUs = 500.0;
    static constexpr double kMaxSafePulseUs = 2500.0;

    // Validates the config and moves the servo to its center (0 deg), so
    // the current angle is known from the start.
    Servo(Pca9685& driver, const ServoConfig& config);

    // Moves to an absolute logical angle, clamped to [minAngleDeg, maxAngleDeg].
    // Returns the angle actually applied.
    double setAngle(double angleDeg);

    // Moves relative to the current angle (same clamping).
    double moveBy(double deltaDeg);

    // Back to 0 deg (straight ahead): the rest position.
    void center();

    [[nodiscard]] double angle() const { return angleDeg_; }
    [[nodiscard]] const ServoConfig& config() const { return config_; }

    // Conversion used by setAngle, public so tools can display it.
    [[nodiscard]] double angleToPulseUs(double angleDeg) const;

private:
    Pca9685& driver_;
    ServoConfig config_;
    double angleDeg_ = 0.0;
};

} // namespace bigbrother
