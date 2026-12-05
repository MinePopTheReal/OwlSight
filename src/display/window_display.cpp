#include "display/window_display.hpp"

#include <opencv2/highgui.hpp>
#include <opencv2/imgproc.hpp>

#include <cstdlib>
#include <stdexcept>

namespace bigbrother {

namespace {

constexpr int kEscapeKey = 27;

} // namespace

WindowDisplay::WindowDisplay(const DisplayConfig& config)
    : config_(config)
{
    if (config_.scale <= 0.0) {
        throw std::invalid_argument("display: scale must be positive");
    }
    // $DISPLAY tells graphical programs where the X server is. `ssh -X` sets
    // it; a plain `ssh` leaves it empty and OpenCV would abort with an
    // obscure Qt error, so we check first and explain.
    const char* xDisplay = std::getenv("DISPLAY");
    if (xDisplay == nullptr || *xDisplay == '\0') {
        throw std::runtime_error(
            "display: no X server ($DISPLAY is empty). Reconnect with `ssh -X <pi>` to open a "
            "window on your computer, or run without --display.");
    }
    // AUTOSIZE: the window takes exactly the size of the image (no resizing
    // on the Pi side, which would send more data over the network).
    cv::namedWindow(name_, cv::WINDOW_AUTOSIZE);
}

WindowDisplay::~WindowDisplay()
{
    // Destructors must not throw: an OpenCV error here is ignored.
    try {
        cv::destroyWindow(name_);
        cv::waitKey(1); // lets the window system actually close it
    } catch (...) {
    }
}

void WindowDisplay::show(const cv::Mat& image)
{
    if (config_.scale == 1.0) {
        cv::imshow(name_, image);
    } else {
        cv::resize(image, scaled_, {}, config_.scale, config_.scale, cv::INTER_LINEAR);
        cv::imshow(name_, scaled_);
    }
    shownOnce_ = true;

    // waitKey does two things: it processes the window's pending events
    // (without it the window stays grey and frozen), and returns the key
    // pressed during that time (-1 if none). 1 ms = do not really wait.
    const int key = cv::waitKey(1);
    if (key == 'q' || key == 'Q' || key == kEscapeKey) {
        quit_ = true;
    }
    // Window closed with its close button: it is no longer visible.
    if (shownOnce_ && cv::getWindowProperty(name_, cv::WND_PROP_VISIBLE) < 1.0) {
        quit_ = true;
    }
}

} // namespace bigbrother
