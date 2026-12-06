#include "control/controller.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace bigbrother {

namespace {

// Longest time step taken into account. After a hiccup (an image arriving
// 1 s late), a huge dt would turn into one big jump: we act as if only this
// much time had passed.
constexpr double kMaxDtS = 0.1;

// Soft dead zone: |error| <= zone gives 0; outside, the zone is subtracted,
// so the output starts from 0 instead of jumping (no step at the threshold).
//
//   output
//     │        ╱
//     │       ╱
//  ───┼──────╱──── error
//    ╱│   zone
//   ╱ │
double applyDeadZone(double error, double zone)
{
    if (std::abs(error) <= zone) {
        return 0.0;
    }
    return error > 0.0 ? error - zone : error + zone;
}

// Moves `value` toward `target` by at most `maxStep`.
double clampedStepToward(double value, double target, double maxStep)
{
    return std::clamp(target - value, -maxStep, maxStep);
}

} // namespace

Controller::Controller(const ControllerConfig& config, cv::Size imageSize)
    : config_(config)
    , imageCenter_(imageSize.width / 2.0f, imageSize.height / 2.0f)
    , degPerPixelX_(config.horizontalFovDeg / imageSize.width)
    , degPerPixelY_(config.verticalFovDeg / imageSize.height)
{
    if (imageSize.width <= 0 || imageSize.height <= 0) {
        throw std::invalid_argument("controller: image size must be positive");
    }
    if (config.horizontalFovDeg <= 0.0 || config.verticalFovDeg <= 0.0) {
        throw std::invalid_argument("controller: field of view must be positive");
    }
    if (config.gainPerSecond < 0.0 || config.smoothingTimeS < 0.0 || config.deadZoneDeg < 0.0
        || config.maxSpeedDegPerS <= 0.0 || config.returnHomeAfterS < 0.0
        || config.returnHomeSpeedDegPerS < 0.0 || config.coastTimeS < 0.0) {
        throw std::invalid_argument("controller: gains, times and speeds must not be negative");
    }
}

PanTilt Controller::update(std::optional<cv::Point2f> faceCenter, double dtS, PanTilt current)
{
    dtS = std::min(dtS, kMaxDtS);
    if (dtS <= 0.0) {
        return {};
    }

    if (faceCenter) {
        timeWithoutFaceS_ = 0.0;
        mode_ = Mode::Tracking;
        return trackStep(*faceCenter, dtS);
    }

    // No face: the old filtered error is meaningless now; start fresh when a
    // face comes back.
    smoothedError_.reset();
    timeWithoutFaceS_ += dtS;
    if (timeWithoutFaceS_ < config_.coastTimeS) {
        // Just lost (blur?): the person is most likely still moving the same
        // way, so keep going instead of stopping and losing them for good.
        mode_ = Mode::Coasting;
        return coastStep(dtS);
    }
    lastSpeed_ = {}; // coasting is over: never resume it later
    if (timeWithoutFaceS_ < config_.returnHomeAfterS) {
        mode_ = Mode::Holding;
        return {}; // short loss: hold still, the person is probably still there
    }
    mode_ = Mode::Returning;
    return returnHomeStep(dtS, current);
}

void Controller::reset()
{
    smoothedError_.reset();
    timeWithoutFaceS_ = 0.0;
    lastSpeed_ = {};
    mode_ = Mode::Holding;
}

PanTilt Controller::trackStep(cv::Point2f faceCenter, double dtS)
{
    // 1. Pixel error -> angle error. Image y grows DOWNWARD but positive tilt
    //    is UP, hence the minus sign on the vertical axis.
    const cv::Point2f errorPx = faceCenter - imageCenter_;
    const PanTilt error{
        .panDeg = errorPx.x * degPerPixelX_,
        .tiltDeg = -errorPx.y * degPerPixelY_,
    };

    // 2. Low-pass filter (exponential smoothing), time-aware:
    //    smoothed += alpha * (new - smoothed), with alpha = 1 - e^(-dt/tau).
    //    The first measurement after a loss is taken as is.
    if (!smoothedError_ || config_.smoothingTimeS == 0.0) {
        smoothedError_ = error;
    } else {
        const double alpha = 1.0 - std::exp(-dtS / config_.smoothingTimeS);
        smoothedError_->panDeg += alpha * (error.panDeg - smoothedError_->panDeg);
        smoothedError_->tiltDeg += alpha * (error.tiltDeg - smoothedError_->tiltDeg);
    }

    // 3. Dead zone, 4. P law (speed = Kp * error), 5. speed limit.
    const auto axisSpeed = [&](double errorDeg) {
        const double speed = config_.gainPerSecond * applyDeadZone(errorDeg, config_.deadZoneDeg);
        return std::clamp(speed, -config_.maxSpeedDegPerS, config_.maxSpeedDegPerS);
    };
    lastSpeed_ = {
        .panDeg = axisSpeed(smoothedError_->panDeg),
        .tiltDeg = axisSpeed(smoothedError_->tiltDeg),
    };

    // 6. speed * dt = step for this image.
    return {.panDeg = lastSpeed_.panDeg * dtS, .tiltDeg = lastSpeed_.tiltDeg * dtS};
}

PanTilt Controller::coastStep(double dtS) const
{
    // The speed decreases linearly from lastSpeed_ (at the loss) to 0 (at
    // coastTimeS):
    //
    //   speed
    //     │╲
    //     │  ╲
    //     │    ╲
    //     └──────╲───── time since the loss
    //            coastTimeS
    const double remaining = 1.0 - timeWithoutFaceS_ / config_.coastTimeS;
    return {
        .panDeg = lastSpeed_.panDeg * remaining * dtS,
        .tiltDeg = lastSpeed_.tiltDeg * remaining * dtS,
    };
}

PanTilt Controller::returnHomeStep(double dtS, PanTilt current) const
{
    const double maxStep = config_.returnHomeSpeedDegPerS * dtS;
    return {
        .panDeg = clampedStepToward(current.panDeg, 0.0, maxStep),
        .tiltDeg = clampedStepToward(current.tiltDeg, 0.0, maxStep),
    };
}

} // namespace bigbrother
