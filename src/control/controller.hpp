#pragma once

#include <opencv2/core.hpp>

#include <optional>

namespace bigbrother {

// A pair of angles, in degrees, using the servos' logical convention:
// positive pan = right, positive tilt = up.
struct PanTilt {
    double panDeg = 0.0;
    double tiltDeg = 0.0;
};

struct ControllerConfig {
    // Camera field of view: converts a pixel error into an angle error.
    // Datasheet values of the OV5647 (to be measured if tracking is imprecise).
    double horizontalFovDeg = 53.5;
    double verticalFovDeg = 41.4;

    // Proportional gain Kp, in 1/s: rotation speed (deg/s) per degree of
    // error. 1/Kp is roughly the time to catch up 63 % of the error.
    double gainPerSecond = 6.0;
    // Time constant of the low-pass filter applied to the error (0 = none).
    double smoothingTimeS = 0.04;
    // Soft dead zone: this amount is subtracted from the error (per axis),
    // so small errors give no movement and larger ones start smoothly.
    double deadZoneDeg = 1.0;
    // Maximum rotation speed of each axis while tracking.
    double maxSpeedDegPerS = 90.0;

    // Face lost while tracking (often a motion-blurred image): keep going
    // with the last speed, slowing down linearly to 0 over this time, instead
    // of stopping dead. 0 = stop at once.
    double coastTimeS = 0.2;

    // When no face has been seen for this long, slowly return to the center.
    double returnHomeAfterS = 3.0;
    double returnHomeSpeedDegPerS = 20.0;
};

// Time-aware proportional controller: turns the position of the tracked face
// into a small angle step for each axis.
//
// Pure computation: it never touches the servos. The caller applies the
// returned step (Servo::moveBy) and passes the current angles back in.
class Controller {
public:
    // What the controller did at the last update().
    enum class Mode {
        Tracking,  // a face is visible: following it
        Coasting,  // face just lost: continuing on the last speed, slowing down
        Holding,   // face lost for a short time: not moving
        Returning, // face lost for long: going back to the center
    };

    // `imageSize`: size of the camera images (its center is the target).
    Controller(const ControllerConfig& config, cv::Size imageSize);

    // Computes the step to apply now.
    //   faceCenter: center of the tracked face, or nothing if none this image
    //   dtS:        seconds elapsed since the previous call
    //   current:    current servo angles (used to return to the center)
    [[nodiscard]] PanTilt update(std::optional<cv::Point2f> faceCenter, double dtS, PanTilt current);

    // Forgets the filter state and the time without a face.
    void reset();

    [[nodiscard]] Mode mode() const { return mode_; }

    // Half-size of the dead zone in image pixels (x, y): a face whose center
    // is inside this rectangle around the image center does not move the arm.
    [[nodiscard]] cv::Size2f deadZonePixels() const
    {
        return {static_cast<float>(config_.deadZoneDeg / degPerPixelX_),
                static_cast<float>(config_.deadZoneDeg / degPerPixelY_)};
    }

private:
    PanTilt trackStep(cv::Point2f faceCenter, double dtS);
    PanTilt coastStep(double dtS) const;
    PanTilt returnHomeStep(double dtS, PanTilt current) const;

    ControllerConfig config_;
    cv::Point2f imageCenter_;
    double degPerPixelX_;
    double degPerPixelY_;

    std::optional<PanTilt> smoothedError_; // filtered error in degrees (empty = no history)
    double timeWithoutFaceS_ = 0.0;
    PanTilt lastSpeed_;   // deg/s commanded at the last tracking step (for coasting)
    Mode mode_ = Mode::Holding;
};

} // namespace bigbrother
