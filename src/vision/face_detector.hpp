#pragma once

#include <opencv2/core.hpp>
#include <opencv2/objdetect/face.hpp>

#include <array>
#include <string>
#include <vector>

namespace bigbrother {

// One face found in an image. Coordinates are in pixels of that image.
struct Face {
    // Order of the 5 landmarks returned by YuNet.
    enum Landmark { RightEye, LeftEye, Nose, RightMouthCorner, LeftMouthCorner };

    cv::Rect2f box;       // bounding box, clamped to the image
    cv::Point2f center;   // center of the face (from the unclamped box)
    float score = 0.0f;   // confidence, 0..1
    std::array<cv::Point2f, 5> landmarks{}; // indexed by Landmark (may lie outside the image)
};

struct FaceDetectorConfig {
    std::string modelPath = "model/face_detection_yunet_2023mar.onnx";
    // Candidates below this confidence are dropped.
    float scoreThreshold = 0.75f;
    // Non-Maximum Suppression: of two boxes overlapping more than this
    // (IoU, 0..1), only the one with the best score is kept.
    float nmsThreshold = 0.3f;
    // Threads used by OpenCV for the neural network. Note: this setting is
    // global to OpenCV (it affects the whole process), not just this detector.
    int threads = 4;
};

// Finds every face in a BGR image with the YuNet neural network.
// Stateless from the caller's point of view: the same image always gives the
// same faces. Choosing which face to follow is FaceTracker's job.
class FaceDetector {
public:
    // Loads the model; throws std::runtime_error if it cannot be loaded.
    explicit FaceDetector(const FaceDetectorConfig& config);

    // Returns all faces found in `image` (BGR, CV_8UC3), best score first.
    // Any image size works; the network input is resized only when it changes.
    [[nodiscard]] std::vector<Face> detect(const cv::Mat& image);

private:
    cv::Ptr<cv::FaceDetectorYN> net_;
    cv::Size inputSize_;  // size the network is currently set up for
    cv::Mat raw_;         // YuNet output, reused between calls (no reallocation)
};

} // namespace bigbrother
