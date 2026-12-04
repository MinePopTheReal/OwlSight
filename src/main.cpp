// Temporary entry point: checks that the YuNet model loads and runs with the
// installed OpenCV version. Will be replaced by the real application loop.

#include <opencv2/core.hpp>
#include <opencv2/objdetect/face.hpp>

#include <iostream>
#include <string>

int main(int argc, char* argv[])
{
    const std::string modelPath =
        (argc > 1) ? argv[1] : "model/face_detection_yunet_2023mar.onnx";

    std::cout << "OpenCV version: " << CV_VERSION << '\n';
    std::cout << "Loading model:  " << modelPath << '\n';

    try {
        const cv::Size inputSize{320, 240};
        cv::Ptr<cv::FaceDetectorYN> detector = cv::FaceDetectorYN::create(
            modelPath, "", inputSize,
            0.75f, // score threshold
            0.3f,  // NMS threshold
            1      // top_k
        );

        // Run one inference on a black image: we only check that it works.
        const cv::Mat blank(inputSize, CV_8UC3, cv::Scalar::all(0));
        cv::Mat faces;
        detector->detect(blank, faces);

        std::cout << "Model OK, faces found on a black image: " << faces.rows << '\n';
    } catch (const cv::Exception& e) {
        std::cerr << "OpenCV error: " << e.what() << '\n';
        return 1;
    }

    return 0;
}
