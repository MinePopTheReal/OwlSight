#include "hardware/servo.hpp"

#include <algorithm>
#include <format>
#include <stdexcept>

namespace bigbrother {

namespace {

double pulseForAngle(const ServoConfig& config, double angleDeg)
{
    // Start from the center pulse, then go up or down depending on the
    // mounting direction.
    const double direction = config.inverted ? -1.0 : 1.0;
    return config.centerPulseUs + direction * angleDeg * config.usPerDegree;
}

} // namespace

void validateServoConfig(const ServoConfig& config)
{
    if (config.channel < 0 || config.channel >= Pca9685::kChannelCount) {
        throw std::invalid_argument(std::format("servo: channel {} does not exist (0-{})", config.channel,
                                                Pca9685::kChannelCount - 1));
    }
    if (config.usPerDegree <= 0.0) {
        throw std::invalid_argument("servo: usPerDegree must be positive");
    }
    // 0 deg is the rest position, so it must be inside the allowed travel.
    if (config.minAngleDeg > 0.0 || config.maxAngleDeg < 0.0) {
        throw std::invalid_argument("servo: the travel [min, max] must contain 0 deg");
    }
    // Both ends of the travel must produce a pulse the servo can accept.
    for (const double limit : {config.minAngleDeg, config.maxAngleDeg}) {
        const double pulse = pulseForAngle(config, limit);
        if (pulse < Servo::kMinSafePulseUs || pulse > Servo::kMaxSafePulseUs) {
            throw std::invalid_argument(std::format(
                "servo: angle {} deg gives a {:.0f} us pulse, outside the safe {}-{} us range",
                limit, pulse, Servo::kMinSafePulseUs, Servo::kMaxSafePulseUs));
        }
    }
}

Servo::Servo(Pca9685& driver, const ServoConfig& config)
    : driver_(driver)
    , config_(config)
{
    validateServoConfig(config_);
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
    return pulseForAngle(config_, angleDeg);
}

} // namespace bigbrother
