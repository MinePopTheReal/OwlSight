#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace bigbrother {

// One device (slave) on a Linux I2C bus, e.g. the PCA9685 at 0x40 on
// /dev/i2c-1. Owns the file descriptor (RAII): opened in the constructor,
// closed in the destructor. Errors are reported with std::system_error.
class I2cDevice {
public:
    I2cDevice(const std::string& busPath, std::uint8_t address);
    ~I2cDevice();

    // A file descriptor must have exactly one owner: no copies, no moves.
    I2cDevice(const I2cDevice&) = delete;
    I2cDevice& operator=(const I2cDevice&) = delete;
    I2cDevice(I2cDevice&&) = delete;
    I2cDevice& operator=(I2cDevice&&) = delete;

    void writeRegister(std::uint8_t reg, std::uint8_t value);

    // Writes consecutive registers starting at startReg in one transaction
    // (the device must have register auto-increment enabled).
    void writeRegisters(std::uint8_t startReg, std::span<const std::uint8_t> values);

    [[nodiscard]] std::uint8_t readRegister(std::uint8_t reg);

private:
    int fd_ = -1;
    std::uint8_t address_;
};

} // namespace bigbrother
