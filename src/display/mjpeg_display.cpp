#include "display/mjpeg_display.hpp"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <cerrno>
#include <chrono>
#include <format>
#include <list>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

#include <arpa/inet.h>  // htonl, htons
#include <netinet/in.h> // sockaddr_in, INADDR_ANY, INADDR_LOOPBACK
#include <poll.h>       // poll
#include <sys/socket.h> // socket, bind, listen, accept4, send, recv
#include <sys/time.h>   // timeval
#include <unistd.h>     // close

using namespace std::chrono_literals;

namespace bigbrother {

namespace {

constexpr int kMaxClients = 4;
// How often blocked waits wake up to check whether we are stopping.
constexpr auto kStopCheckPeriod = 200ms;
// A client that does not read for this long is considered gone.
constexpr int kSocketTimeoutS = 2;

// The page served at "/": just the stream, scaled up by the BROWSER (free:
// no extra data on the network, unlike scaling on the Pi).
constexpr std::string_view kIndexPage =
    "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width\">"
    "<title>BigBrother</title>"
    "<style>body{margin:0;background:#111;display:flex;align-items:center;"
    "justify-content:center;height:100vh}"
    "img{width:min(100vw,133vh);image-rendering:auto}</style></head>"
    "<body><img src=\"/stream\" alt=\"camera stream\"></body></html>";

// RAII owner of a file descriptor (here: a socket). Closes it when destroyed,
// like I2cDevice does for /dev/i2c-1.
class UniqueFd {
public:
    explicit UniqueFd(int fd) : fd_(fd) {}
    ~UniqueFd()
    {
        if (fd_ >= 0) {
            ::close(fd_);
        }
    }
    UniqueFd(const UniqueFd&) = delete;
    UniqueFd& operator=(const UniqueFd&) = delete;

    [[nodiscard]] int get() const { return fd_; }

private:
    int fd_;
};

// Increments a counter for as long as the object exists (RAII again): the
// viewer count stays right whichever way the streaming loop ends.
class CountGuard {
public:
    explicit CountGuard(std::atomic<int>& counter) : counter_(counter) { ++counter_; }
    ~CountGuard() { --counter_; }
    CountGuard(const CountGuard&) = delete;
    CountGuard& operator=(const CountGuard&) = delete;

private:
    std::atomic<int>& counter_;
};

[[noreturn]] void throwSystemError(const std::string& what)
{
    throw std::system_error(errno, std::generic_category(), what);
}

// send() may send only part of the data: loop until everything is sent.
// MSG_NOSIGNAL: when the browser has closed the connection, Linux would
// otherwise send us the SIGPIPE signal, whose default action KILLS the
// program (the arm would not even be parked). With it, send() just fails.
bool sendAll(int fd, const void* data, std::size_t size)
{
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    while (size > 0) {
        const ssize_t sent = ::send(fd, bytes, size, MSG_NOSIGNAL);
        if (sent <= 0) {
            return false; // browser gone, or not reading for kSocketTimeoutS
        }
        bytes += sent;
        size -= static_cast<std::size_t>(sent);
    }
    return true;
}

bool sendAll(int fd, std::string_view text)
{
    return sendAll(fd, text.data(), text.size());
}

// Reads the browser's request headers (they end with an empty line) and
// returns the requested path, e.g. "/" or "/stream". Empty on error.
//
// A request looks like:
//   GET /stream HTTP/1.1\r\n
//   Host: localhost:8080\r\n
//   ...\r\n
//   \r\n
std::string readRequestPath(int fd)
{
    std::string request;
    char buffer[1024];
    while (request.find("\r\n\r\n") == std::string::npos && request.size() < 8192) {
        const ssize_t received = ::recv(fd, buffer, sizeof(buffer), 0);
        if (received <= 0) {
            return {};
        }
        request.append(buffer, static_cast<std::size_t>(received));
    }
    // First line: "<METHOD> <PATH> <VERSION>"
    const std::size_t firstSpace = request.find(' ');
    const std::size_t secondSpace = request.find(' ', firstSpace + 1);
    if (firstSpace == std::string::npos || secondSpace == std::string::npos
        || request.compare(0, firstSpace, "GET") != 0) {
        return {};
    }
    return request.substr(firstSpace + 1, secondSpace - firstSpace - 1);
}

void setTimeouts(int fd)
{
    const timeval timeout{.tv_sec = kSocketTimeoutS, .tv_usec = 0};
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
}

} // namespace

MjpegDisplay::MjpegDisplay(const DisplayConfig& config)
    : config_(config)
    , encodeParams_{cv::IMWRITE_JPEG_QUALITY, config.jpegQuality}
{
    if (config_.scale <= 0.0 || config_.jpegQuality < 1 || config_.jpegQuality > 100
        || config_.webPort < 1 || config_.webPort > 65535) {
        throw std::invalid_argument("web display: bad scale, JPEG quality or port");
    }

    // 1. Create a TCP socket (SOCK_STREAM = TCP: a reliable, ordered byte
    //    stream, what HTTP runs on).
    listenFd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listenFd_ < 0) {
        throwSystemError("web display: socket");
    }
    try {
        // Allows restarting the program right away on the same port (without
        // it, Linux keeps the port reserved for ~1 min after we close it).
        const int yes = 1;
        ::setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

        // 2. Choose the address to listen on:
        //    127.0.0.1 (loopback) = only programs on the Pi itself, which
        //    includes an SSH tunnel; 0.0.0.0 (any) = every network interface.
        //    htonl/htons convert numbers to the network byte order (most
        //    significant byte first), whatever the processor uses.
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(config_.webAllowNetwork ? INADDR_ANY : INADDR_LOOPBACK);
        address.sin_port = htons(static_cast<std::uint16_t>(config_.webPort));
        if (::bind(listenFd_, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0) {
            throwSystemError(std::format("web display: cannot use port {} (already used by "
                                         "another program?)", config_.webPort));
        }

        // 3. Start accepting connections (up to 8 waiting in line).
        if (::listen(listenFd_, 8) < 0) {
            throwSystemError("web display: listen");
        }
    } catch (...) {
        ::close(listenFd_); // the destructor will not run: clean up here
        throw;
    }

    // 4. Start the server thread. jthread passes it a stop_token, which
    //    becomes "stop requested" when the jthread is stopped or destroyed.
    server_ = std::jthread([this](std::stop_token stop) { serve(stop); });
}

MjpegDisplay::~MjpegDisplay()
{
    server_.request_stop();
    server_.join(); // returns once the server and all client threads are done
    ::close(listenFd_);
}

void MjpegDisplay::show(const cv::Mat& image)
{
    // Nobody watching: do not spend 2-4 ms encoding a JPEG for nothing.
    if (viewers_.load() == 0) {
        return;
    }

    const cv::Mat* source = &image;
    if (config_.scale != 1.0) {
        cv::resize(image, scaled_, {}, config_.scale, config_.scale, cv::INTER_LINEAR);
        source = &scaled_;
    }

    // Encode OUTSIDE the lock, into a brand-new buffer: client threads may
    // still be sending the previous one.
    auto jpeg = std::make_shared<Jpeg>();
    cv::imencode(".jpg", *source, *jpeg, encodeParams_);

    {
        std::lock_guard lock(mutex_);
        latest_ = std::move(jpeg);
        ++frameId_;
    }
    newFrame_.notify_all(); // wake EVERY client thread (several browsers)
}

void MjpegDisplay::serve(std::stop_token stop)
{
    // Each client runs in its own jthread. Destroying a jthread stops and
    // joins it, so when this function returns (list destroyed), every client
    // thread has finished.
    struct Client {
        std::shared_ptr<std::atomic<bool>> done = std::make_shared<std::atomic<bool>>(false);
        std::jthread thread;
    };
    std::list<Client> clients;

    while (!stop.stop_requested()) {
        // Forget the clients whose thread has finished.
        clients.remove_if([](const Client& client) { return client.done->load(); });

        // Wait for a new connection, but at most kStopCheckPeriod, so that a
        // stop request is noticed quickly. poll() = "wake me up when this
        // socket has something for me, or after this timeout".
        pollfd waiting{.fd = listenFd_, .events = POLLIN, .revents = 0};
        const int ready = ::poll(&waiting, 1, static_cast<int>(kStopCheckPeriod.count()));
        if (ready <= 0) {
            continue; // timeout (or interrupted by a signal): check stop, loop
        }

        // accept(): take the next waiting connection; it gets its own socket.
        const int clientFd = ::accept4(listenFd_, nullptr, nullptr, SOCK_CLOEXEC);
        if (clientFd < 0) {
            continue;
        }
        if (static_cast<int>(clients.size()) >= kMaxClients) {
            sendAll(clientFd, "HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\n\r\n"
                              "Too many viewers\n");
            ::close(clientFd);
            continue;
        }

        Client& client = clients.emplace_back();
        client.thread = std::jthread(
            [this, clientFd, done = client.done](std::stop_token clientStop) {
                handleClient(clientStop, clientFd);
                done->store(true);
            });
    }
}

void MjpegDisplay::handleClient(std::stop_token stop, int clientFd)
{
    const UniqueFd socket(clientFd); // closed whatever happens below
    setTimeouts(clientFd);

    const std::string path = readRequestPath(clientFd);
    if (path == "/" || path == "/index.html") {
        sendAll(clientFd, std::format("HTTP/1.1 200 OK\r\n"
                                      "Content-Type: text/html; charset=utf-8\r\n"
                                      "Content-Length: {}\r\n"
                                      "Connection: close\r\n\r\n",
                                      kIndexPage.size()));
        sendAll(clientFd, kIndexPage);
    } else if (path == "/stream") {
        stream(stop, clientFd);
    } else if (!path.empty()) {
        sendAll(clientFd, "HTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\n"
                          "Connection: close\r\n\r\nNot found\n");
    }
}

void MjpegDisplay::stream(std::stop_token stop, int clientFd)
{
    // "multipart/x-mixed-replace": the response is a series of parts, each
    // one REPLACING the previous one on screen. With JPEG parts, the browser
    // shows a video. "frame" is the separator between parts (the boundary).
    if (!sendAll(clientFd, "HTTP/1.1 200 OK\r\n"
                           "Content-Type: multipart/x-mixed-replace; boundary=frame\r\n"
                           "Cache-Control: no-cache\r\n"
                           "Connection: close\r\n\r\n")) {
        return;
    }

    const CountGuard viewer(viewers_); // from now on, show() encodes JPEGs
    std::uint64_t sentId = 0;

    while (!stop.stop_requested()) {
        std::shared_ptr<const Jpeg> jpeg;
        {
            std::unique_lock lock(mutex_);
            // Sleep until a newer image exists, a stop is requested, or the
            // period elapses (then simply check again).
            if (!newFrame_.wait_for(lock, stop, kStopCheckPeriod,
                                    [&] { return frameId_ != sentId && latest_ != nullptr; })) {
                continue;
            }
            jpeg = latest_; // shared ownership: no copy of the image bytes
            sentId = frameId_;
        }
        // Send OUTSIDE the lock: a slow browser must not block the others.
        const std::string partHeader = std::format(
            "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: {}\r\n\r\n", jpeg->size());
        if (!sendAll(clientFd, partHeader) || !sendAll(clientFd, jpeg->data(), jpeg->size())
            || !sendAll(clientFd, "\r\n")) {
            return; // browser tab closed: end of this client
        }
    }
}

} // namespace bigbrother
