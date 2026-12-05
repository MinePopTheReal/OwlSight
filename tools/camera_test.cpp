// Manual camera test: captures for a few seconds, measures the real frame
// rate, and saves the last image to check colors and orientation.
//
// Run from the repo root:
//     ./build/camera_test [output.jpg]

#include "vision/camera.hpp"

#include <opencv2/imgcodecs.hpp>

#include <chrono>
#include <exception>
#include <format>
#include <iostream>
#include <string>

using namespace std::chrono_literals;
using bigbrother::Camera;
using bigbrother::CameraConfig;

int main(int argc, char* argv[])
{
    const std::string outputPath = (argc > 1) ? argv[1] : "build/camera_test.jpg";
    constexpr auto kDuration = 5s;

    try {
        Camera camera(CameraConfig{});
        std::cout << std::format("Camera started at {}x{}, capturing for {} s...\n",
                                 camera.size().width, camera.size().height, kDuration.count());

        cv::Mat frame;
        int delivered = 0;
        int timeouts = 0;
        const auto start = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - start < kDuration) {
            if (camera.waitForFrame(frame, 200ms)) {
                ++delivered;
            } else {
                ++timeouts;
            }
        }
        const double seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

        std::cout << std::format("Images received from libcamera: {} ({:.1f} fps)\n",
                                 camera.framesReceived(), camera.framesReceived() / seconds);
        std::cout << std::format("Images delivered to the loop:   {} ({:.1f} fps), timeouts: {}\n",
                                 delivered, delivered / seconds, timeouts);

        if (frame.empty()) {
            std::cerr << "No image received.\n";
            return 1;
        }
        // Average of each channel, in OpenCV's B, G, R order.
        const cv::Scalar mean = cv::mean(frame);
        std::cout << std::format("Last image: {}x{}, {} channels, mean B={:.0f} G={:.0f} R={:.0f}\n",
                                 frame.cols, frame.rows, frame.channels(), mean[0], mean[1], mean[2]);

        if (!cv::imwrite(outputPath, frame)) {
            std::cerr << "Cannot write " << outputPath << '\n';
            return 1;
        }
        std::cout << "Saved: " << outputPath << '\n';
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }
    return 0;
}
