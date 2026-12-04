#include "hardware/i2c_device.hpp"

#include <array>
#include <cerrno>
#include <format>
#include <stdexcept>
#include <system_error>

#include <fcntl.h>         // open
#include <linux/i2c-dev.h> // I2C_SLAVE
#include <sys/ioctl.h>     // ioctl
#include <unistd.h>        // close, read, write

namespace bigbrother {

namespace {

// Largest single write we allow: 1 register byte + 32 data bytes.
constexpr std::size_t kMaxWriteSize = 33;

// Builds an exception from the current errno (set by the failed system call).
[[noreturn]] void throwSystemError(int errorCode, const std::string& what)
{
    throw std::system_error(errorCode, std::generic_category(), what);
}

} // namespace

I2cDevice::I2cDevice(const std::string& busPath, std::uint8_t address)
    : fd_(::open(busPath.c_str(), O_RDWR | O_CLOEXEC))
    , address_(address)
{
    if (fd_ < 0) {
        throwSystemError(errno, std::format("cannot open I2C bus '{}'", busPath));
    }

    // Tell the kernel which slave address the following read/write talk to.
    if (::ioctl(fd_, I2C_SLAVE, address) < 0) {
        const int savedErrno = errno; // close() could overwrite errno
        // The constructor did not finish, so the destructor will NOT run:
        // we must release the descriptor ourselves before throwing.
        ::close(fd_);
        throwSystemError(savedErrno,
                         std::format("cannot select I2C address {:#04x} on '{}'", address, busPath));
    }
}

I2cDevice::~I2cDevice()
{
    if (fd_ >= 0) {
        ::close(fd_);
    }
}

void I2cDevice::writeRegister(std::uint8_t reg, std::uint8_t value)
{
    const std::array<std::uint8_t, 1> data{value};
    writeRegisters(reg, data);
}

void I2cDevice::writeRegisters(std::uint8_t startReg, std::span<const std::uint8_t> values)
{
    if (values.size() + 1 > kMaxWriteSize) {
        throw std::invalid_argument("I2C write too large");
    }

    // On the wire: [register address][data 0][data 1]...
    std::array<std::uint8_t, kMaxWriteSize> buffer{};
    buffer[0] = startReg;
    for (std::size_t i = 0; i < values.size(); ++i) {
        buffer[i + 1] = values[i];
    }

    const auto size = values.size() + 1;
    const ssize_t written = ::write(fd_, buffer.data(), size);
    if (written != static_cast<ssize_t>(size)) {
        throwSystemError(errno, std::format("I2C write to device {:#04x}, register {:#04x} failed",
                                            address_, startReg));
    }
}

std::uint8_t I2cDevice::readRegister(std::uint8_t reg)
{
    // First write the register address, then read one byte from it.
    if (::write(fd_, &reg, 1) != 1) {
        throwSystemError(errno, std::format("I2C register select {:#04x} on device {:#04x} failed",
                                            reg, address_));
    }
    std::uint8_t value = 0;
    if (::read(fd_, &value, 1) != 1) {
        throwSystemError(errno, std::format("I2C read of register {:#04x} on device {:#04x} failed",
                                            reg, address_));
    }
    return value;
}

} // namespace bigbrother
