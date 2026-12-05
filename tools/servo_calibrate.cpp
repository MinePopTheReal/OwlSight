// Interactive servo calibration: move one servo by hand with the keyboard,
// mark the "straight ahead" position and both mechanical limits, and get the
// matching ServoConfig values.
//
// Run from the repo root, with the servo power supply ON:
//     ./build/servo_calibrate <channel>
//
// Keys:  ← / →  : -10 / +10 us       ↓ / ↑ : -1 / +1 us
//        c      : mark CENTER (camera straight ahead)
//        n      : mark NEGATIVE limit (left for pan, down for tilt)
//        p      : mark POSITIVE limit (right for pan, up for tilt)
//        x      : quit (Ctrl+C works too)

#include "hardware/pca9685.hpp"
#include "hardware/servo.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <exception>
#include <format>
#include <iostream>
#include <optional>
#include <string>
#include <system_error>
#include <thread>

#include <termios.h> // terminal settings
#include <unistd.h>  // read, STDIN_FILENO

using namespace std::chrono_literals;
using bigbrother::Pca9685;
using bigbrother::Servo;
using bigbrother::ServoConfig;

namespace {

constexpr double kStartPulseUs = 1500.0;
constexpr double kCoarseStepUs = 10.0;
constexpr double kFineStepUs = 1.0;
// Safety margin removed from each measured limit, so the arm stops just
// before touching the frame.
constexpr double kLimitMarginDeg = 2.0;

constexpr char kCtrlC = 3;
constexpr char kEscape = 27;

// RAII: puts the terminal in "raw" mode (keys delivered one by one, not
// echoed) and ALWAYS restores the original settings in the destructor, even
// if an exception is thrown. Otherwise the user's shell would stay broken.
class RawTerminal {
public:
    RawTerminal()
    {
        if (::tcgetattr(STDIN_FILENO, &saved_) != 0) {
            throw std::system_error(errno, std::generic_category(), "stdin is not a terminal");
        }
        termios raw = saved_;
        // ICANON: line-by-line input (wait for Enter) -> off
        // ECHO:   print typed keys                    -> off
        // ISIG:   Ctrl+C kills the program            -> off, we handle it ourselves
        raw.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO | ISIG);
        raw.c_cc[VMIN] = 1;  // read() returns as soon as 1 byte is available
        raw.c_cc[VTIME] = 0; // no timeout
        ::tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    }

    ~RawTerminal() { ::tcsetattr(STDIN_FILENO, TCSANOW, &saved_); }

    RawTerminal(const RawTerminal&) = delete;
    RawTerminal& operator=(const RawTerminal&) = delete;

private:
    termios saved_{};
};

enum class Key { Left, Right, Up, Down, Center, Negative, Positive, Quit, Other };

Key readKey()
{
    char c = 0;
    if (::read(STDIN_FILENO, &c, 1) != 1) {
        return Key::Quit;
    }
    // Arrow keys arrive as 3 bytes: ESC '[' then 'A' (up), 'B' (down),
    // 'C' (right) or 'D' (left).
    if (c == kEscape) {
        char seq[2] = {};
        if (::read(STDIN_FILENO, seq, 2) != 2 || seq[0] != '[') {
            return Key::Other;
        }
        switch (seq[1]) {
        case 'A': return Key::Up;
        case 'B': return Key::Down;
        case 'C': return Key::Right;
        case 'D': return Key::Left;
        default: return Key::Other;
        }
    }
    switch (c) {
    case 'c': return Key::Center;
    case 'n': return Key::Negative;
    case 'p': return Key::Positive;
    case 'x':
    case kCtrlC: return Key::Quit;
    default: return Key::Other;
    }
}

std::string describe(const std::optional<double>& pulse)
{
    return pulse ? std::format("{:.0f} us", *pulse) : std::string("-");
}

void printStatus(int channel, double pulse, const std::optional<double>& center,
                 const std::optional<double>& negative, const std::optional<double>& positive)
{
    // \r goes back to the start of the line, \x1b[K erases the rest of it:
    // the status line is redrawn in place instead of scrolling.
    std::cout << std::format("\r\x1b[Kchannel {} | pulse {:4.0f} us | center {} | neg {} | pos {}",
                             channel, pulse, describe(center), describe(negative), describe(positive))
              << std::flush;
}

void printResult(int channel, const std::optional<double>& center,
                 const std::optional<double>& negative, const std::optional<double>& positive)
{
    std::cout << "\n\n";
    if (!center || !negative || !positive) {
        std::cout << "Not all positions were marked (c, n, p): no config to suggest.\n";
        return;
    }
    const bool negativeIsAbove = *negative > *center;
    const bool positiveIsAbove = *positive > *center;
    if (negativeIsAbove == positiveIsAbove) {
        std::cout << "Both limits are on the same side of the center: please redo the calibration.\n";
        return;
    }

    // A limit marked at a safety bound means the tool stopped the servo, not
    // the frame: the real mechanical limit was not reached.
    for (const double limit : {*negative, *positive}) {
        if (limit <= Servo::kMinSafePulseUs || limit >= Servo::kMaxSafePulseUs) {
            std::cout << std::format(
                "Note: a limit was marked at the {:.0f} us safety bound: the frame was not "
                "reached, the servo's own range is the limit on that side.\n",
                limit);
        }
    }

    const double usPerDegree = ServoConfig{}.usPerDegree;
    const double minDeg = -std::abs(*negative - *center) / usPerDegree + kLimitMarginDeg;
    const double maxDeg = std::abs(*positive - *center) / usPerDegree - kLimitMarginDeg;

    std::cout << std::format(
        "Suggested config (limits include a {} deg safety margin).\n"
        "Paste it in config/bigbrother.toml, replacing XXX by pan or tilt:\n\n"
        "[servos.XXX]\n"
        "channel = {}\n"
        "center_pulse_us = {:.0f}\n"
        "inverted = {}\n"
        "min_angle_deg = {:.1f}\n"
        "max_angle_deg = {:.1f}\n",
        kLimitMarginDeg, channel, *center, negativeIsAbove ? "true" : "false", minDeg, maxDeg);
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc != 2) {
        std::cerr << "usage: " << argv[0] << " <channel 0-15>\n";
        return 1;
    }

    try {
        const int channel = std::stoi(argv[1]);

        Pca9685 pca("/dev/i2c-1");
        double pulse = kStartPulseUs;
        pca.setPulseWidth(channel, pulse);

        std::optional<double> center;
        std::optional<double> negative;
        std::optional<double> positive;

        std::cout << "Calibrating channel " << channel << "\n"
                  << "  arrows: <- -> = -/+10 us, down/up = -/+1 us\n"
                  << "  c = center, n = negative limit (left/down), p = positive limit (right/up), x = quit\n\n";

        {
            // Raw mode only lives inside this block: the terminal is back to
            // normal before the results are printed.
            RawTerminal terminal;
            printStatus(channel, pulse, center, negative, positive);

            bool running = true;
            while (running) {
                switch (readKey()) {
                case Key::Left: pulse -= kCoarseStepUs; break;
                case Key::Right: pulse += kCoarseStepUs; break;
                case Key::Down: pulse -= kFineStepUs; break;
                case Key::Up: pulse += kFineStepUs; break;
                case Key::Center: center = pulse; break;
                case Key::Negative: negative = pulse; break;
                case Key::Positive: positive = pulse; break;
                case Key::Quit: running = false; break;
                case Key::Other: break;
                }
                pulse = std::clamp(pulse, Servo::kMinSafePulseUs, Servo::kMaxSafePulseUs);
                pca.setPulseWidth(channel, pulse);
                printStatus(channel, pulse, center, negative, positive);
            }
        }

        printResult(channel, center, negative, positive);

        // Park: back to the center (or the start pulse), wait, release.
        pca.setPulseWidth(channel, center.value_or(kStartPulseUs));
        std::this_thread::sleep_for(1s);
        pca.sleep();
        std::cout << "\nParked, servo released.\n";
    } catch (const std::exception& e) {
        std::cerr << "\nError: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
