#pragma once

#include <opencv2/core.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

// Forward declarations: we only use pointers to these libcamera types here,
// so the compiler does not need their full definition. Files that include
// camera.hpp therefore do not depend on libcamera's headers.
namespace libcamera {
class Camera;
class CameraConfiguration;
class CameraManager;
class FrameBuffer;
class FrameBufferAllocator;
class Request;
class Stream;
} // namespace libcamera

namespace bigbrother {

struct CameraConfig {
    cv::Size size{320, 240};
    // libcamera picks the frame rate inside this range: fast when there is
    // enough light, slower (longer exposure) when it is dark.
    double minFps = 30.0;
    double maxFps = 60.0;
    // Number of buffers rotating between libcamera and us.
    unsigned int bufferCount = 4;
};

// Captures BGR images (CV_8UC3) from the first CSI camera with libcamera.
//
// libcamera delivers images asynchronously, from its own thread, through
// onRequestCompleted(). Each image is copied into a "mailbox" that only keeps
// the latest one; the main loop picks it up with waitForFrame().
class Camera {
public:
    // Reserves, configures and starts the camera.
    explicit Camera(const CameraConfig& config);
    // Stops and releases the camera.
    ~Camera();

    Camera(const Camera&) = delete;
    Camera& operator=(const Camera&) = delete;

    // Waits until an image newer than the last one returned is available,
    // at most `timeout`. Returns false on timeout.
    // `frame` then shares the image memory (no copy); that memory is never
    // written again by the camera.
    bool waitForFrame(cv::Mat& frame, std::chrono::milliseconds timeout);

    [[nodiscard]] cv::Size size() const { return size_; }
    // Total number of images received from libcamera since the start.
    [[nodiscard]] std::uint64_t framesReceived() const;

private:
    // A buffer's pixels, made readable by our process with mmap().
    struct MappedPlane {
        void* address = nullptr; // start of the mapping (for munmap)
        std::size_t length = 0;  // size of the mapping (for munmap)
        const std::uint8_t* pixels = nullptr; // first pixel of the image
    };

    void mapBuffers();
    void onRequestCompleted(libcamera::Request* request); // runs in libcamera's thread
    void cleanup() noexcept;

    cv::Size size_;
    std::size_t stride_ = 0; // bytes per image row (may be > width * 3)

    // Declaration order matters: members are destroyed in reverse order, and
    // the manager must outlive the camera, which must outlive its buffers.
    std::unique_ptr<libcamera::CameraManager> manager_;
    std::shared_ptr<libcamera::Camera> camera_;
    std::unique_ptr<libcamera::CameraConfiguration> configuration_;
    std::unique_ptr<libcamera::FrameBufferAllocator> allocator_;
    std::vector<std::unique_ptr<libcamera::Request>> requests_;
    std::map<const libcamera::FrameBuffer*, MappedPlane> mappings_;
    libcamera::Stream* stream_ = nullptr;
    bool acquired_ = false;
    bool started_ = false;

    // The mailbox, shared between libcamera's thread and the main thread.
    mutable std::mutex mutex_;             // protects the 4 members below
    std::condition_variable newFrame_;     // "doorbell" rung for each new image
    cv::Mat latest_;                       // last image received
    std::uint64_t received_ = 0;           // number of images received
    std::uint64_t delivered_ = 0;          // value of received_ at the last waitForFrame
    bool requeue_ = false;                 // false once stopping: buffers are no longer given back
};

} // namespace bigbrother
