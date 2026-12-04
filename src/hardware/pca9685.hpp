#pragma once

#include "hardware/i2c_device.hpp"

#include <cstdint>
#include <string>

namespace bigbrother {

// Driver for the NXP PCA9685: 16-channel, 12-bit PWM generator over I2C.
// Works in microseconds of pulse width; knows nothing about servos or angles.
class Pca9685 {
public:
    static constexpr std::uint8_t kDefaultAddress = 0x40;
    static constexpr int kChannelCount = 16;

    // Opens the device, turns every output off, and sets the PWM frequency.
    // oscillatorHz: internal clock, nominally 25 MHz (clones may differ a bit).
    explicit Pca9685(const std::string& busPath,
                     std::uint8_t address = kDefaultAddress,
                     double pwmFrequencyHz = 50.0,
                     double oscillatorHz = 25'000'000.0);

    // Safety net: puts the chip to sleep (all outputs off, servos go limp).
    ~Pca9685();

    Pca9685(const Pca9685&) = delete;
    Pca9685& operator=(const Pca9685&) = delete;

    void setFrequency(double hz);

    // Real frequency produced by the chip (the prescaler is an integer, so it
    // is slightly different from the requested one).
    [[nodiscard]] double frequency() const { return frequencyHz_; }

    // Sets the high-time of one channel's pulse, in microseconds.
    void setPulseWidth(int channel, double microseconds);

    void turnOff(int channel);
    void turnOffAll();

    // Low-power mode: oscillator stopped, every output off.
    void sleep();

private:
    void checkChannel(int channel) const;
    void writeChannel(std::uint8_t firstRegister, std::uint16_t onTicks, std::uint16_t offTicks);

    I2cDevice device_;
    double oscillatorHz_;
    double frequencyHz_ = 0.0;
};

} // namespace bigbrother
