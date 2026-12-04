#include "hardware/servo.hpp"

#include <algorithm>
#include <format>
#include <stdexcept>

namespace bigbrother {

Servo::Servo(Pca9685& driver, const ServoConfig& config)
    : driver_(driver)
    , config_(config)
{
    if (config_.usPerDegree <= 0.0) {
        throw std::invalid_argument("servo: usPerDegree must be positive");
    }
    // 0 deg is the rest position, so it must be inside the allowed travel.
    if (config_.minAngleDeg > 0.0 || config_.maxAngleDeg < 0.0) {
        throw std::invalid_argument("servo: the travel [min, max] must contain 0 deg");
    }
    // Both ends of the travel must produce a pulse the servo can accept.
    for (const double limit : {config_.minAngleDeg, config_.maxAngleDeg}) {
        const double pulse = angleToPulseUs(limit);
        if (pulse < kMinSafePulseUs || pulse > kMaxSafePulseUs) {
            throw std::invalid_argument(std::format(
                "servo: angle {} deg gives a {:.0f} us pulse, outside the safe {}-{} us range",
                limit, pulse, kMinSafePulseUs, kMaxSafePulseUs));
        }
    }

    center();
}

double Servo::setAngle(double angleDeg)
{
    const double clamped = std::clamp(angleDeg, config_.minAngleDeg, config_.maxAngleDeg);
    driver_.setPulseWidth(config_.channel, angleToPulseUs(clamped));
    angleDeg_ = clamped;
    return clamped;
}

double Servo::moveBy(double deltaDeg)
{
    return setAngle(angleDeg_ + deltaDeg);
}

void Servo::center()
{
    setAngle(0.0);
}

double Servo::angleToPulseUs(double angleDeg) const
{
    // Start from the center pulse, then go up or down depending on the
    // mounting direction.
    const double direction = config_.inverted ? -1.0 : 1.0;
    return config_.centerPulseUs + direction * angleDeg * config_.usPerDegree;
}

} // namespace bigbrother
