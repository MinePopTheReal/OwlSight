#pragma once

#include "display/display.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <vector>

namespace bigbrother {

// Streams the images to web browsers as MJPEG ("Motion JPEG": a series of
// JPEG images, each one replacing the previous one), through a tiny
// hand-written HTTP server.
//
//   http://<host>:<port>/        a page showing the stream
//   http://<host>:<port>/stream  the stream itself
//
// Threads:
//   - the main loop calls show(): encodes a JPEG (only if someone watches)
//     and drops it in a one-image mailbox;
//   - a server thread accepts connections;
//   - one thread per connected browser sends it the latest JPEGs.
// The tracking loop therefore never waits for the network.
class MjpegDisplay final : public Display {
public:
    // Starts listening; throws std::system_error if the port cannot be used.
    explicit MjpegDisplay(const DisplayConfig& config);
    // Stops the server and every client thread.
    ~MjpegDisplay() override;

    void show(const cv::Mat& image) override;

    // Number of browsers currently watching the stream.
    [[nodiscard]] int viewerCount() const { return viewers_.load(); }

private:
    using Jpeg = std::vector<std::uint8_t>;

    void serve(std::stop_token stop);                      // server thread
    void handleClient(std::stop_token stop, int clientFd); // one per browser
    void stream(std::stop_token stop, int clientFd);

    DisplayConfig config_;
    std::vector<int> encodeParams_;
    cv::Mat scaled_;
    int listenFd_ = -1; // the "listening" socket: where new connections arrive

    // Mailbox shared between the main loop (writer) and the client threads
    // (readers). shared_ptr: a client keeps "its" JPEG alive while sending
    // it, even if show() has already replaced it in the mailbox.
    std::mutex mutex_;
    std::condition_variable_any newFrame_; // "_any": can also be woken by a stop_token
    std::shared_ptr<const Jpeg> latest_;
    std::uint64_t frameId_ = 0;

    std::atomic<int> viewers_{0};

    // Declared LAST on purpose: members are destroyed in reverse order, so
    // the thread is stopped and joined before the mutex, mailbox... it uses
    // are destroyed.
    std::jthread server_;
};

} // namespace bigbrother
