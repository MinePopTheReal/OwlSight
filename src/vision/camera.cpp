#include "vision/camera.hpp"

#include <libcamera/libcamera.h>

#include <array>
#include <cerrno>
#include <cstdlib>
#include <format>
#include <stdexcept>
#include <system_error>

#include <sys/mman.h> // mmap, munmap

namespace bigbrother {

namespace {

// libcamera expresses frame durations in microseconds.
std::int64_t fpsToFrameDurationUs(double fps)
{
    return static_cast<std::int64_t>(1'000'000.0 / fps);
}

} // namespace

Camera::Camera(const CameraConfig& config)
    : size_(config.size)
{
    if (config.minFps <= 0.0 || config.minFps > config.maxFps) {
        throw std::invalid_argument("camera: frame rate range must satisfy 0 < minFps <= maxFps");
    }

    // libcamera is very talkative (INFO messages): only show warnings and
    // errors, unless the user already chose a level in the environment
    // (last argument 0 = do not overwrite an existing value).
    ::setenv("LIBCAMERA_LOG_LEVELS", "*:WARN", 0);

    // If anything below throws, the destructor will NOT run (the object was
    // never fully built): undo what was already done, then rethrow.
    try {
        // 1. The manager lists the cameras.
        manager_ = std::make_unique<libcamera::CameraManager>();
        if (manager_->start() != 0) {
            throw std::runtime_error("camera: cannot start the libcamera camera manager");
        }
        if (manager_->cameras().empty()) {
            throw std::runtime_error("camera: no camera detected");
        }

        // 2. Reserve the first camera for us alone.
        camera_ = manager_->cameras().front();
        if (camera_->acquire() != 0) {
            throw std::runtime_error("camera: cannot acquire the camera (already used by another program?)");
        }
        acquired_ = true;

        // 3. Fill the "order form": one stream, BGR pixels, our size.
        //    (libcamera's RGB888 stores bytes as B, G, R = OpenCV's BGR.)
        configuration_ = camera_->generateConfiguration({libcamera::StreamRole::Viewfinder});
        libcamera::StreamConfiguration& streamConfig = configuration_->at(0);
        streamConfig.pixelFormat = libcamera::formats::RGB888;
        streamConfig.size = {static_cast<unsigned int>(size_.width),
                             static_cast<unsigned int>(size_.height)};
        streamConfig.bufferCount = config.bufferCount;

        // validate() may change what is not possible: refuse any change to
        // the format or size, since the rest of the program relies on them.
        if (configuration_->validate() == libcamera::CameraConfiguration::Invalid) {
            throw std::runtime_error("camera: configuration rejected by libcamera");
        }
        if (streamConfig.pixelFormat != libcamera::formats::RGB888
            || streamConfig.size.width != static_cast<unsigned int>(size_.width)
            || streamConfig.size.height != static_cast<unsigned int>(size_.height)) {
            throw std::runtime_error(std::format("camera: {}x{} BGR is not supported (got {})",
                                                 size_.width, size_.height, streamConfig.toString()));
        }
        if (camera_->configure(configuration_.get()) != 0) {
            throw std::runtime_error("camera: cannot apply the configuration");
        }
        stream_ = streamConfig.stream();
        stride_ = streamConfig.stride;

        // 4. Allocate the buffers and make their pixels readable (mmap).
        allocator_ = std::make_unique<libcamera::FrameBufferAllocator>(camera_);
        if (allocator_->allocate(stream_) < 0) {
            throw std::runtime_error("camera: cannot allocate buffers");
        }
        mapBuffers();

        // 5. One request ("order slip") per buffer.
        for (const auto& buffer : allocator_->buffers(stream_)) {
            std::unique_ptr<libcamera::Request> request = camera_->createRequest();
            if (!request || request->addBuffer(stream_, buffer.get()) != 0) {
                throw std::runtime_error("camera: cannot create a capture request");
            }
            requests_.push_back(std::move(request));
        }

        // 6. Be called back each time a request is completed.
        camera_->requestCompleted.connect(this, &Camera::onRequestCompleted);

        // 7. Start with the frame rate range, then queue every request.
        libcamera::ControlList controls(libcamera::controls::controls);
        controls.set(libcamera::controls::FrameDurationLimits,
                     {fpsToFrameDurationUs(config.maxFps), fpsToFrameDurationUs(config.minFps)});
        if (camera_->start(&controls) != 0) {
            throw std::runtime_error("camera: cannot start capturing");
        }
        started_ = true;
        {
            std::lock_guard lock(mutex_);
            requeue_ = true;
        }

        for (const auto& request : requests_) {
            if (camera_->queueRequest(request.get()) != 0) {
                throw std::runtime_error("camera: cannot queue a capture request");
            }
        }
    } catch (...) {
        cleanup();
        throw;
    }
}

Camera::~Camera()
{
    cleanup();
}

bool Camera::waitForFrame(cv::Mat& frame, std::chrono::milliseconds timeout)
{
    std::unique_lock lock(mutex_);
    // Sleep until the doorbell rings AND there is an image we have not
    // delivered yet (the condition protects against spurious wake-ups).
    const bool gotFrame = newFrame_.wait_for(lock, timeout, [this] { return received_ != delivered_; });
    if (!gotFrame) {
        return false;
    }
    delivered_ = received_;
    frame = latest_; // shares the memory, no copy (cv::Mat is reference-counted)
    return true;
}

std::uint64_t Camera::framesReceived() const
{
    std::lock_guard lock(mutex_);
    return received_;
}

void Camera::mapBuffers()
{
    for (const auto& buffer : allocator_->buffers(stream_)) {
        // BGR is a single-plane format: all pixels are in planes()[0].
        const libcamera::FrameBuffer::Plane& plane = buffer->planes()[0];

        // mmap offsets must be aligned on memory pages: map from the start
        // of the buffer's memory and add the plane offset ourselves.
        const std::size_t length = plane.offset + plane.length;
        void* address = ::mmap(nullptr, length, PROT_READ, MAP_SHARED, plane.fd.get(), 0);
        if (address == MAP_FAILED) {
            throw std::system_error(errno, std::generic_category(), "camera: mmap failed");
        }
        mappings_[buffer.get()] = MappedPlane{
            .address = address,
            .length = length,
            .pixels = static_cast<const std::uint8_t*>(address) + plane.offset,
        };
    }
}

void Camera::onRequestCompleted(libcamera::Request* request)
{
    // Requests still queued when the camera stops come back cancelled.
    if (request->status() == libcamera::Request::RequestCancelled) {
        return;
    }

    const libcamera::FrameBuffer* buffer = request->findBuffer(stream_);
    const MappedPlane& mapped = mappings_.at(buffer);

    // Wrap the buffer's pixels in a cv::Mat WITHOUT copying (it only points
    // to them), then make our own copy. The copy happens outside the lock so
    // the main thread is never blocked for long.
    const cv::Mat view(size_, CV_8UC3, const_cast<std::uint8_t*>(mapped.pixels), stride_);
    cv::Mat copy = view.clone();

    {
        std::lock_guard lock(mutex_);
        latest_ = std::move(copy); // the previous image is freed when nobody uses it anymore
        ++received_;
    }
    newFrame_.notify_one(); // ring the doorbell

    // Give the buffer back to libcamera for a future image, unless we are
    // stopping. Checked and done under the lock, so cleanup() cannot call
    // stop() between the check and the queueing.
    std::lock_guard lock(mutex_);
    if (requeue_) {
        request->reuse(libcamera::Request::ReuseBuffers);
        camera_->queueRequest(request);
    }
}

void Camera::cleanup() noexcept
{
    // Called by the destructor, or by the constructor if it failed half way:
    // each step checks whether it is needed.
    {
        // From now on, the callback no longer requeues its buffers.
        std::lock_guard lock(mutex_);
        requeue_ = false;
    }
    if (started_) {
        camera_->stop(); // waits for all requests to come back (cancelled)
        started_ = false;
    }
    if (camera_) {
        camera_->requestCompleted.disconnect(this);
    }
    for (const auto& [buffer, mapped] : mappings_) {
        ::munmap(mapped.address, mapped.length);
    }
    mappings_.clear();
    requests_.clear();
    allocator_.reset();
    if (acquired_) {
        camera_->release();
        acquired_ = false;
    }
    camera_.reset();
    configuration_.reset();
    if (manager_) {
        manager_->stop();
        manager_.reset();
    }
}

} // namespace bigbrother
