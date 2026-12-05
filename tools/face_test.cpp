// First real pipeline: camera -> face detector -> face tracker.
// Prints once per second the frame rate, the detection time and the tracked
// face, then saves an annotated image (last image where a face was seen).
//
// Run from the repo root:
//     ./build/face_test [seconds] [output.jpg]
//
// In the saved image: tracked face in green, other faces in gray, the 5
// landmarks as dots, and a cross at the image center.

#include "display/overlay.hpp"
#include "vision/camera.hpp"
#include "vision/face_detector.hpp"
#include "vision/face_tracker.hpp"

#include <opencv2/imgcodecs.hpp>

#include <chrono>
#include <exception>
#include <format>
#include <iostream>
#include <optional>
#include <string>

using namespace std::chrono_literals;
using namespace bigbrother;
using Clock = std::chrono::steady_clock;

int main(int argc, char* argv[])
{
    const int seconds = (argc > 1) ? std::stoi(argv[1]) : 10;
    const std::string outputPath = (argc > 2) ? argv[2] : "build/face_test.jpg";

    try {
        Camera camera(CameraConfig{});
        FaceDetector detector(FaceDetectorConfig{});
        FaceTracker tracker;
        const cv::Point2f imageCenter(camera.size().width / 2.0f, camera.size().height / 2.0f);
        std::cout << std::format("Running for {} s (camera {}x{})...\n", seconds,
                                 camera.size().width, camera.size().height);

        cv::Mat frame;
        cv::Mat lastWithFace;
        std::vector<Face> facesOfLast;
        std::optional<Face> trackedOfLast;

        // Statistics over the current one-second window.
        int frames = 0;
        double detectMsTotal = 0.0;
        auto windowStart = Clock::now();
        const auto end = windowStart + std::chrono::seconds(seconds);

        while (Clock::now() < end) {
            if (!camera.waitForFrame(frame, 200ms)) {
                std::cout << "  (no image within 200 ms)\n";
                continue;
            }

            const auto t0 = Clock::now();
            const std::vector<Face> faces = detector.detect(frame);
            const auto t1 = Clock::now();
            const std::optional<Face> tracked = tracker.update(faces, t1);

            ++frames;
            detectMsTotal += std::chrono::duration<double, std::milli>(t1 - t0).count();
            if (tracked) {
                // `frame` shares the camera's image: clone before drawing on it.
                lastWithFace = frame.clone();
                facesOfLast = faces;
                trackedOfLast = tracked;
            }

            const auto now = Clock::now();
            if (now - windowStart >= 1s) {
                const double window = std::chrono::duration<double>(now - windowStart).count();
                std::string line = std::format("{:5.1f} fps | detect {:4.1f} ms | {} face(s)",
                                               frames / window, detectMsTotal / frames, faces.size());
                if (tracked) {
                    const cv::Point2f error = tracked->center - imageCenter;
                    line += std::format(" | tracked center ({:3.0f},{:3.0f}) error ({:+4.0f},{:+4.0f}) score {:.2f}",
                                        tracked->center.x, tracked->center.y, error.x, error.y, tracked->score);
                } else {
                    line += tracker.isLocked() ? " | lost (still locked)" : " | no face";
                }
                std::cout << line << '\n';
                frames = 0;
                detectMsTotal = 0.0;
                windowStart = now;
            }
        }

        if (lastWithFace.empty()) {
            std::cout << "No face seen, nothing saved.\n";
            return 0;
        }
        Overlay overlay;
        overlay.faces = facesOfLast;
        overlay.tracked = trackedOfLast;
        drawOverlay(lastWithFace, overlay);
        if (!cv::imwrite(outputPath, lastWithFace)) {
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
