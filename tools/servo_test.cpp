// Manual hardware test: moves each servo by a few degrees around its center,
// checks the saturation, then parks the arm (center, pause, outputs off).
//
// Run from the repo root, with the servo power supply ON:
//     ./build/servo_test
//
// Expected with a correct calibration: positive angles go RIGHT (pan) and
// UP (tilt).

#include "hardware/pca9685.hpp"
#include "hardware/servo.hpp"

#include <chrono>
#include <exception>
#include <iostream>
#include <thread>

using namespace std::chrono_literals;
using bigbrother::Pca9685;
using bigbrother::Servo;
using bigbrother::ServoConfig;

namespace {

// Values measured with tools/servo_calibrate on 2026-12-04 (both sides were
// limited by the 500-2500 us safety bounds, not by the frame).
const ServoConfig kPanConfig{
    .channel = 1,
    .centerPulseUs = 1500,
    .inverted = true,
    .minAngleDeg = -88.0,
    .maxAngleDeg = 88.0,
};
const ServoConfig kTiltConfig{
    .channel = 0,
    .centerPulseUs = 1885,
    .inverted = true,
    .minAngleDeg = -53.4,
    .maxAngleDeg = 122.7,
};

void moveAndReport(Servo& servo, const char* name, double angleDeg)
{
    const double applied = servo.setAngle(angleDeg);
    std::cout << name << " -> requested " << angleDeg << " deg, applied " << applied << " deg ("
              << servo.angleToPulseUs(applied) << " us)\n";
    std::this_thread::sleep_for(700ms);
}

} // namespace

int main()
{
    try {
        Pca9685 pca("/dev/i2c-1");
        std::cout << "PCA9685 ready, real PWM frequency: " << pca.frequency() << " Hz\n";

        Servo pan(pca, kPanConfig);
        Servo tilt(pca, kTiltConfig);
        std::cout << "Both servos centered.\n";
        std::this_thread::sleep_for(1s);

        moveAndReport(pan, "pan  (right)", 10.0);
        moveAndReport(pan, "pan  (left) ", -10.0);
        moveAndReport(pan, "pan         ", 0.0);
        moveAndReport(tilt, "tilt (up)   ", 10.0);
        moveAndReport(tilt, "tilt (down) ", -10.0);
        moveAndReport(tilt, "tilt        ", 0.0);

        // Scale check: from +45 to -45 the pan must sweep a RIGHT ANGLE (90 deg).
        std::cout << "Scale check: the pan should now sweep a right angle (90 deg)\n";
        moveAndReport(pan, "pan  (+45)  ", 45.0);
        std::this_thread::sleep_for(1s);
        moveAndReport(pan, "pan  (-45)  ", -45.0);
        std::this_thread::sleep_for(1s);
        moveAndReport(pan, "pan         ", 0.0);

        // Saturation check: must be clamped to maxAngleDeg, not sent as is.
        std::cout << "pan moveBy(+500) -> applied " << pan.moveBy(500.0) << " deg\n";
        std::this_thread::sleep_for(1s);

        // Parking: center, wait for the servos to get there, release.
        pan.center();
        tilt.center();
        std::this_thread::sleep_for(1s);
        pca.sleep();
        std::cout << "Parked, servos released.\n";
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
