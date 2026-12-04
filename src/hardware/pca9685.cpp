#include "hardware/pca9685.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <stdexcept>
#include <thread>

namespace bigbrother {

namespace {

// Register map (PCA9685 datasheet, section 7.3).
constexpr std::uint8_t kRegMode1 = 0x00;
constexpr std::uint8_t kRegMode2 = 0x01;
constexpr std::uint8_t kRegLed0OnL = 0x06; // channel n starts at 0x06 + 4 * n
constexpr std::uint8_t kRegAllLedOnL = 0xFA;
constexpr std::uint8_t kRegPrescale = 0xFE;

// MODE1 bits.
constexpr std::uint8_t kMode1Restart = 0x80;
constexpr std::uint8_t kMode1AutoIncrement = 0x20;
constexpr std::uint8_t kMode1Sleep = 0x10;

// MODE2 bits.
constexpr std::uint8_t kMode2OutDrv = 0x04; // totem-pole outputs (needed for servos)

// 12-bit counter: one PWM period is split into 4096 ticks.
constexpr int kTicksPerPeriod = 4096;
// Bit 4 of the *_OFF_H register forces the output fully off.
constexpr std::uint16_t kFullOffBit = 0x1000;

// Prescaler limits from the datasheet.
constexpr int kPrescaleMin = 3;
constexpr int kPrescaleMax = 255;

// The oscillator needs at most 500 us to stabilize after leaving sleep.
constexpr auto kOscillatorStartup = std::chrono::microseconds(500);

} // namespace

Pca9685::Pca9685(const std::string& busPath, std::uint8_t address, double pwmFrequencyHz,
                 double oscillatorHz)
    : device_(busPath, address)
    , oscillatorHz_(oscillatorHz)
{
    // The chip keeps its registers as long as it is powered: a previous run
    // may have left channels active. Switch everything off first so no servo
    // jumps to an old position when the oscillator restarts.
    turnOffAll();
    device_.writeRegister(kRegMode2, kMode2OutDrv);
    // Awake, register auto-increment on, "All Call" address disabled.
    device_.writeRegister(kRegMode1, kMode1AutoIncrement);
    std::this_thread::sleep_for(kOscillatorStartup);

    setFrequency(pwmFrequencyHz);
}

Pca9685::~Pca9685()
{
    // A destructor must never throw: if the bus is gone, there is nothing
    // more we can do anyway.
    try {
        sleep();
    } catch (...) {
    }
}

void Pca9685::setFrequency(double hz)
{
    // Datasheet formula: prescale = round(osc / (4096 * freq)) - 1
    const long prescale = std::lround(oscillatorHz_ / (kTicksPerPeriod * hz)) - 1;
    if (prescale < kPrescaleMin || prescale > kPrescaleMax) {
        throw std::out_of_range(std::format("PWM frequency {} Hz is out of the PCA9685 range", hz));
    }

    // PRE_SCALE can only be written while the chip is asleep.
    const std::uint8_t oldMode = device_.readRegister(kRegMode1);
    device_.writeRegister(kRegMode1, static_cast<std::uint8_t>((oldMode & ~kMode1Restart) | kMode1Sleep));
    device_.writeRegister(kRegPrescale, static_cast<std::uint8_t>(prescale));
    device_.writeRegister(kRegMode1, static_cast<std::uint8_t>(oldMode & ~kMode1Sleep));
    std::this_thread::sleep_for(kOscillatorStartup);
    // RESTART resumes the PWM outputs that were active before the sleep.
    device_.writeRegister(kRegMode1, static_cast<std::uint8_t>((oldMode & ~kMode1Sleep) | kMode1Restart));

    frequencyHz_ = oscillatorHz_ / (kTicksPerPeriod * static_cast<double>(prescale + 1));
}

void Pca9685::setPulseWidth(int channel, double microseconds)
{
    checkChannel(channel);

    const double periodUs = 1'000'000.0 / frequencyHz_;
    if (microseconds < 0.0 || microseconds >= periodUs) {
        throw std::out_of_range(std::format("pulse width {} us does not fit in a {:.0f} us period",
                                            microseconds, periodUs));
    }

    // Convert a duration into a number of ticks of the 12-bit counter.
    const auto offTicks = static_cast<std::uint16_t>(
        std::lround(microseconds / periodUs * kTicksPerPeriod));

    // The output goes high at tick 0 and low at tick offTicks.
    writeChannel(static_cast<std::uint8_t>(kRegLed0OnL + 4 * channel), 0,
                 std::min<std::uint16_t>(offTicks, kTicksPerPeriod - 1));
}

void Pca9685::turnOff(int channel)
{
    checkChannel(channel);
    writeChannel(static_cast<std::uint8_t>(kRegLed0OnL + 4 * channel), 0, kFullOffBit);
}

void Pca9685::turnOffAll()
{
    writeChannel(kRegAllLedOnL, 0, kFullOffBit);
}

void Pca9685::sleep()
{
    const std::uint8_t mode = device_.readRegister(kRegMode1);
    device_.writeRegister(kRegMode1, static_cast<std::uint8_t>(mode | kMode1Sleep));
}

void Pca9685::checkChannel(int channel) const
{
    if (channel < 0 || channel >= kChannelCount) {
        throw std::out_of_range(std::format("PCA9685 channel {} does not exist (0-15)", channel));
    }
}

void Pca9685::writeChannel(std::uint8_t firstRegister, std::uint16_t onTicks, std::uint16_t offTicks)
{
    // 4 registers per channel: ON_L, ON_H, OFF_L, OFF_H (low byte first).
    const std::array<std::uint8_t, 4> data{
        static_cast<std::uint8_t>(onTicks & 0xFF),
        static_cast<std::uint8_t>(onTicks >> 8),
        static_cast<std::uint8_t>(offTicks & 0xFF),
        static_cast<std::uint8_t>(offTicks >> 8),
    };
    device_.writeRegisters(firstRegister, data);
}

} // namespace bigbrother
