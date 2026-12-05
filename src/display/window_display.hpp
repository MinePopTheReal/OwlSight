#pragma once

#include "display/display.hpp"

#include <string>

namespace bigbrother {

// Shows the images in a window with OpenCV (cv::imshow). On this headless Pi
// the window only exists through SSH X11 forwarding (`ssh -X`): it opens on
// the computer you connected from.
// Keys in the window: q or Esc = quit (as does closing the window).
class WindowDisplay final : public Display {
public:
    // Throws std::runtime_error if no X server is reachable ($DISPLAY empty).
    explicit WindowDisplay(const DisplayConfig& config);
    ~WindowDisplay() override;

    void show(const cv::Mat& image) override;
    [[nodiscard]] bool quitRequested() const override { return quit_; }

private:
    DisplayConfig config_;
    std::string name_ = "BigBrother";
    cv::Mat scaled_; // reused between calls when scale != 1
    bool shownOnce_ = false;
    bool quit_ = false;
};

} // namespace bigbrother
