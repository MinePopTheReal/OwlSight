#pragma once

#include "vision/face_detector.hpp"

#include <opencv2/core.hpp>

#include <optional>
#include <string>
#include <vector>

namespace bigbrother {

// Everything drawn on top of a camera image. Independent of where the image
// goes (window, future web stream...): any Display can reuse it.
struct Overlay {
    std::vector<Face> faces;          // all detected faces (gray)
    std::optional<Face> tracked;      // the followed one (green)
    std::optional<cv::Size2f> deadZoneHalfSize; // rectangle around the center
    std::string status;               // one line of text at the bottom
};

// Draws `overlay` on `image` (modified in place).
void drawOverlay(cv::Mat& image, const Overlay& overlay);

} // namespace bigbrother
