#include "display/overlay.hpp"

#include <opencv2/imgproc.hpp>

#include <format>

namespace bigbrother {

namespace {

// Colors are B, G, R in OpenCV.
const cv::Scalar kGreen{0, 255, 0};
const cv::Scalar kGray{160, 160, 160};
const cv::Scalar kRed{0, 0, 255};
const cv::Scalar kYellow{0, 220, 255};
const cv::Scalar kWhite{255, 255, 255};
const cv::Scalar kBlack{0, 0, 0};

constexpr int kFont = cv::FONT_HERSHEY_SIMPLEX;
constexpr double kFontScale = 0.4;

// Text with a black outline, readable on any background.
void drawText(cv::Mat& image, const std::string& text, cv::Point origin, const cv::Scalar& color)
{
    cv::putText(image, text, origin, kFont, kFontScale, kBlack, 3, cv::LINE_AA);
    cv::putText(image, text, origin, kFont, kFontScale, color, 1, cv::LINE_AA);
}

void drawFace(cv::Mat& image, const Face& face, const cv::Scalar& color)
{
    cv::rectangle(image, face.box, color, 1);
    for (const cv::Point2f& point : face.landmarks) {
        cv::circle(image, point, 2, color, cv::FILLED);
    }
    drawText(image, std::format("{:.2f}", face.score), face.box.tl() + cv::Point2f(0, -4), color);
}

} // namespace

void drawOverlay(cv::Mat& image, const Overlay& overlay)
{
    const cv::Point2f center(image.cols / 2.0f, image.rows / 2.0f);

    // Dead zone: the arm stops once the face center is inside this rectangle.
    if (overlay.deadZoneHalfSize) {
        const cv::Point2f half(overlay.deadZoneHalfSize->width, overlay.deadZoneHalfSize->height);
        cv::rectangle(image, center - half, center + half, kYellow, 1);
    }
    cv::drawMarker(image, center, kRed, cv::MARKER_CROSS, 12, 1);

    for (const Face& face : overlay.faces) {
        drawFace(image, face, kGray);
    }
    if (overlay.tracked) {
        drawFace(image, *overlay.tracked, kGreen);
        // Line from the image center to the face center = the error the
        // controller tries to cancel.
        cv::line(image, center, overlay.tracked->center, kGreen, 1, cv::LINE_AA);
    }

    if (!overlay.status.empty()) {
        drawText(image, overlay.status, {4, image.rows - 6}, kWhite);
    }
}

} // namespace bigbrother
