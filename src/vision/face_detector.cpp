#include "vision/face_detector.hpp"

#include <algorithm>
#include <filesystem>
#include <format>
#include <stdexcept>

namespace bigbrother {

namespace {

// YuNet output: one row per face, 15 float columns.
//   0..3   box x, y, width, height
//   4..13  5 landmarks as (x, y) pairs
//   14     score
constexpr int kColumns = 15;
constexpr int kFirstLandmarkColumn = 4;
constexpr int kScoreColumn = 14;

// Initial network size; detect() adapts it to the real image size.
const cv::Size kDefaultInputSize{320, 240};

Face parseRow(const float* row, cv::Size imageSize)
{
    const cv::Rect2f rawBox(row[0], row[1], row[2], row[3]);
    const cv::Rect2f imageArea(0.0f, 0.0f, static_cast<float>(imageSize.width),
                               static_cast<float>(imageSize.height));

    Face face;
    // The center comes from the raw box: if the face is cut by the image
    // border, this is still the best estimate of where the real face is.
    face.center = {rawBox.x + rawBox.width / 2.0f, rawBox.y + rawBox.height / 2.0f};
    // `&` between two rectangles = their intersection: the part of the box
    // that is inside the image.
    face.box = rawBox & imageArea;
    face.score = row[kScoreColumn];
    for (std::size_t i = 0; i < face.landmarks.size(); ++i) {
        const int column = kFirstLandmarkColumn + 2 * static_cast<int>(i);
        face.landmarks[i] = {row[column], row[column + 1]};
    }
    return face;
}

} // namespace

FaceDetector::FaceDetector(const FaceDetectorConfig& config)
    : inputSize_(kDefaultInputSize)
{
    if (config.scoreThreshold < 0.0f || config.scoreThreshold > 1.0f
        || config.nmsThreshold < 0.0f || config.nmsThreshold > 1.0f) {
        throw std::invalid_argument("face detector: thresholds must be between 0 and 1");
    }
    if (config.threads < 1) {
        throw std::invalid_argument("face detector: threads must be >= 1");
    }
    // Checked here because OpenCV's own error for a missing file is cryptic.
    if (!std::filesystem::is_regular_file(config.modelPath)) {
        throw std::runtime_error(std::format(
            "face detector: model not found: {} (run from the repository root?)", config.modelPath));
    }

    cv::setNumThreads(config.threads);
    try {
        net_ = cv::FaceDetectorYN::create(config.modelPath, "", inputSize_,
                                          config.scoreThreshold, config.nmsThreshold);
    } catch (const cv::Exception& e) {
        throw std::runtime_error(std::format("face detector: cannot load {}: {}", config.modelPath, e.what()));
    }
}

std::vector<Face> FaceDetector::detect(const cv::Mat& image)
{
    if (image.empty() || image.type() != CV_8UC3) {
        throw std::invalid_argument("face detector: expected a non-empty BGR image (CV_8UC3)");
    }
    if (image.size() != inputSize_) {
        inputSize_ = image.size();
        net_->setInputSize(inputSize_);
    }

    net_->detect(image, raw_);

    std::vector<Face> faces;
    // No face: OpenCV leaves the output empty (0 rows).
    if (raw_.empty()) {
        return faces;
    }
    CV_Assert(raw_.type() == CV_32F && raw_.cols == kColumns);

    faces.reserve(static_cast<std::size_t>(raw_.rows));
    for (int i = 0; i < raw_.rows; ++i) {
        faces.push_back(parseRow(raw_.ptr<float>(i), image.size()));
    }
    std::ranges::sort(faces, std::ranges::greater{}, &Face::score);
    return faces;
}

} // namespace bigbrother
