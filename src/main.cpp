// BigBrother: follows a human face with the camera-carrying arm.
//
//   camera -> face detector -> face tracker -> controller -> servos
//
// Run from the repo root (the model path is relative to it), with the servo
// power supply ON:
//     ./build/bigbrother                      track for real
//     ./build/bigbrother --dry-run            everything runs, but the servos never move
//     ./build/bigbrother --config <file>      another config (default: config/bigbrother.toml)
//     ./build/bigbrother --display window     also show the camera in a window (needs `ssh -X`)
//     ./build/bigbrother --display web        ...or stream it to a web browser
//
// Ctrl+C (or `kill`, or q / Esc in the window) stops cleanly: the arm goes back to the center and the
// servos are released.

#include "config/config.hpp"
#include "control/controller.hpp"
#include "display/mjpeg_display.hpp"
#include "display/overlay.hpp"
#include "display/window_display.hpp"
#include "hardware/pca9685.hpp"
#include "hardware/servo.hpp"
#include "vision/camera.hpp"
#include "vision/face_detector.hpp"
#include "vision/face_tracker.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <exception>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include <signal.h> // sigaction (POSIX)

using namespace std::chrono_literals;
using namespace bigbrother;
using Clock = std::chrono::steady_clock;

namespace {

// ---------------------------------------------------------------------------
// Stop request (Ctrl+C / kill)
// ---------------------------------------------------------------------------

// Set by the signal handler, read by the main loop. A signal can interrupt
// the program anywhere, and may even be delivered to one of libcamera's
// threads: a lock-free atomic is safe in both situations.
std::atomic<bool> gStopRequested{false};
static_assert(std::atomic<bool>::is_always_lock_free);

// Runs "in the middle" of whatever the program was doing: it must only do
// async-signal-safe things. Setting a lock-free atomic is; printing, I2C,
// mutexes or memory allocation are NOT.
extern "C" void onStopSignal(int /*signal*/)
{
    gStopRequested.store(true);
}

void installStopHandler()
{
    struct sigaction action {};
    action.sa_handler = onStopSignal;
    sigemptyset(&action.sa_mask); // block no other signal while the handler runs
    action.sa_flags = 0;
    ::sigaction(SIGINT, &action, nullptr);  // Ctrl+C
    ::sigaction(SIGTERM, &action, nullptr); // kill, system shutdown
}

// ---------------------------------------------------------------------------
// The arm: real servos, or simulated ones in dry-run mode
// ---------------------------------------------------------------------------

// Owns the servos and parks the arm when destroyed. Because it is RAII, the
// parking happens on every way out of main(): normal end, Ctrl+C (the loop
// ends normally) and exceptions.
class Arm {
public:
    Arm(const AppConfig& config, bool dryRun)
        : panConfig_(config.pan)
        , tiltConfig_(config.tilt)
    {
        if (dryRun) {
            return; // no hardware at all: angles are only simulated
        }
        // emplace() builds the object directly inside the optional: needed
        // because Pca9685 and Servo can be neither copied nor moved.
        pca_.emplace(config.hardware.i2cBus, config.hardware.pca9685Address);
        pan_.emplace(*pca_, panConfig_); // the Servo constructor centers it
        tilt_.emplace(*pca_, tiltConfig_);
    }

    ~Arm()
    {
        // A destructor must not throw: an I2C error here is only reported.
        try {
            park();
        } catch (const std::exception& e) {
            std::cerr << "Warning: could not park the arm: " << e.what() << '\n';
        }
    }

    Arm(const Arm&) = delete;
    Arm& operator=(const Arm&) = delete;

    [[nodiscard]] bool isDryRun() const { return !pca_.has_value(); }

    [[nodiscard]] PanTilt angles() const
    {
        if (isDryRun()) {
            return simulated_;
        }
        return {.panDeg = pan_->angle(), .tiltDeg = tilt_->angle()};
    }

    void moveBy(PanTilt step)
    {
        if (isDryRun()) {
            // Same clamping as Servo, so the simulation stays realistic.
            simulated_.panDeg = std::clamp(simulated_.panDeg + step.panDeg,
                                           panConfig_.minAngleDeg, panConfig_.maxAngleDeg);
            simulated_.tiltDeg = std::clamp(simulated_.tiltDeg + step.tiltDeg,
                                            tiltConfig_.minAngleDeg, tiltConfig_.maxAngleDeg);
            return;
        }
        pan_->moveBy(step.panDeg);
        tilt_->moveBy(step.tiltDeg);
    }

private:
    // Center, wait for the servos to get there, then release them.
    void park()
    {
        if (isDryRun()) {
            return;
        }
        pan_->center();
        tilt_->center();
        std::this_thread::sleep_for(1s);
        pca_->sleep();
        std::cout << "Arm parked, servos released.\n";
    }

    ServoConfig panConfig_;
    ServoConfig tiltConfig_;
    // Declaration order matters: the servos refer to the PCA9685, so it is
    // declared first (built first, destroyed last).
    std::optional<Pca9685> pca_;
    std::optional<Servo> pan_;
    std::optional<Servo> tilt_;
    PanTilt simulated_;
};

// ---------------------------------------------------------------------------
// Once-per-second status line
// ---------------------------------------------------------------------------

std::string_view modeName(Controller::Mode mode)
{
    switch (mode) {
    case Controller::Mode::Tracking:
        return "tracking";
    case Controller::Mode::Coasting:
        return "coasting";
    case Controller::Mode::Holding:
        return "holding";
    case Controller::Mode::Returning:
        return "returning";
    }
    return "?";
}

class StatusPrinter {
public:
    // Accounts for one processed image.
    void addFrame(double detectMs) {
        ++frames_;
        detectMsTotal_ += detectMs;
    }

    // Accounts for one image shown (only with --display).
    void addDisplay(double displayMs) {
        ++displayed_;
        displayMsTotal_ += displayMs;
    }

    // Prints a line if one second has passed since the last one.
    void maybePrint(Clock::time_point now, std::optional<cv::Point2f> faceError, PanTilt angles,
                    Controller::Mode mode, bool dryRun)
    {
        if (now - windowStart_ < 1s || frames_ == 0) {
            return;
        }
        const double seconds = std::chrono::duration<double>(now - windowStart_).count();
        const std::string error = faceError
            ? std::format("({:+4.0f},{:+4.0f}) px", faceError->x, faceError->y)
            : std::string("    none    ");
        std::string display;
        if (displayed_ > 0) {
            display = std::format(" | display {:4.1f} ms ({:.0f} fps)", displayMsTotal_ / displayed_,
                                  displayed_ / seconds);
        }
        std::cout << std::format("{:5.1f} fps | detect {:4.1f} ms | face error {} | pan {:+6.1f}° tilt {:+6.1f}° | {}{}{}\n",
                                 frames_ / seconds, detectMsTotal_ / frames_, error, angles.panDeg,
                                 angles.tiltDeg, modeName(mode), dryRun ? " (dry run)" : "", display);
        frames_ = 0;
        detectMsTotal_ = 0.0;
        displayed_ = 0;
        displayMsTotal_ = 0.0;
        windowStart_ = now;
    }

private:
    int frames_ = 0;
    double detectMsTotal_ = 0.0;
    int displayed_ = 0;
    double displayMsTotal_ = 0.0;
    Clock::time_point windowStart_ = Clock::now();
};

// ---------------------------------------------------------------------------

void printUsage(const char* program)
{
    std::cout << "Usage: " << program << " [--config <file>] [--dry-run] [--display window|web]\n"
              << "  --config <file>  configuration file (default: " << kDefaultConfigPath << ")\n"
              << "  --dry-run        run the whole pipeline without moving the servos\n"
              << "  --display window show the camera in a window (connect with `ssh -X`;\n"
              << "                   q or Esc in the window quits)\n"
              << "  --display web    stream the camera to a web browser ([display] in the config)\n";
}

enum class DisplayKind { None, Window, Web };

// Tells the user how to open the web stream.
void printWebAccess(const DisplayConfig& config)
{
    if (config.webAllowNetwork) {
        std::cout << std::format("Web stream: http://<this Pi's IP>:{}  (find the IP with `hostname -I`;\n"
                                 "            anyone on the local network can watch)\n", config.webPort);
    } else {
        std::cout << std::format("Web stream (local only). On your computer, open a tunnel:\n"
                                 "    ssh -N -L {0}:localhost:{0} <user>@<pi>\n"
                                 "then browse to http://localhost:{0}\n", config.webPort);
    }
}

int run(const std::string& configPath, bool dryRun, DisplayKind displayKind)
{
    installStopHandler();

    const LoadedConfig loaded = loadConfig(configPath);
    for (const std::string& warning : loaded.warnings) {
        std::cerr << "Warning: " << warning << '\n';
    }
    const AppConfig& config = loaded.config;
    std::cout << "Config: " << configPath << '\n';

    // Software first, hardware last: if the camera or the model fails, the
    // arm has not moved yet.
    Camera camera(config.camera);
    FaceDetector detector(config.detector);
    FaceTracker tracker(config.tracker);
    Controller controller(config.controller, camera.size());
    const cv::Point2f imageCenter(camera.size().width / 2.0f, camera.size().height / 2.0f);

    // Optional display, seen only through the Display interface. Empty
    // pointer = headless (the default).
    std::unique_ptr<Display> display;
    if (displayKind == DisplayKind::Window) {
        display = std::make_unique<WindowDisplay>(config.display);
    } else if (displayKind == DisplayKind::Web) {
        display = std::make_unique<MjpegDisplay>(config.display);
        printWebAccess(config.display);
    }
    // Minimum time between two images shown (0 = show every image).
    const auto displayPeriod = config.display.maxFps > 0.0
        ? std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / config.display.maxFps))
        : Clock::duration::zero();
    std::optional<Clock::time_point> lastShown;
    double smoothedFps = 0.0; // for the text drawn on the image
    cv::Mat annotated;

    Arm arm(config, dryRun); // from here on, the arm is parked whatever happens
    std::cout << (dryRun ? "Dry run: the servos will NOT move.\n" : "Tracking started.\n")
              << (displayKind == DisplayKind::Window ? "Press Ctrl+C, or q / Esc in the window, to stop.\n"
                                                     : "Press Ctrl+C to stop.\n");

    StatusPrinter status;
    cv::Mat frame;
    std::optional<Clock::time_point> previous; // time of the previous image

    while (!gStopRequested.load()) {
        // At most 200 ms without checking the stop flag.
        if (!camera.waitForFrame(frame, 200ms)) {
            continue;
        }
        const auto now = Clock::now();
        // dt = time since the previous image (0 for the very first one).
        const double dtS = previous ? std::chrono::duration<double>(now - *previous).count() : 0.0;
        previous = now;

        const std::vector<Face> faces = detector.detect(frame);
        const double detectMs = std::chrono::duration<double, std::milli>(Clock::now() - now).count();

        const std::optional<Face> face = tracker.update(faces, now);
        const std::optional<cv::Point2f> faceCenter =
            face ? std::optional(face->center) : std::nullopt;

        const PanTilt step = controller.update(faceCenter, dtS, arm.angles());
        arm.moveBy(step);

        status.addFrame(detectMs);
        status.maybePrint(Clock::now(),
                          faceCenter ? std::optional(*faceCenter - imageCenter) : std::nullopt,
                          arm.angles(), controller.mode(), dryRun);

        if (display && dtS > 0.0) {
            smoothedFps += 0.1 * (1.0 / dtS - smoothedFps); // calm number to read
        }
        const auto displayNow = Clock::now();
        if (display && (!lastShown || displayNow - *lastShown >= displayPeriod)) {
            lastShown = displayNow;
            // Draw on a copy: `frame` shares its memory with the camera's
            // mailbox, which we must not scribble on.
            frame.copyTo(annotated);
            const PanTilt angles = arm.angles();
            drawOverlay(annotated, Overlay{
                .faces = faces,
                .tracked = face,
                .deadZoneHalfSize = controller.deadZonePixels(),
                // Short enough to fit in 320 pixels.
                .status = std::format("{:.0f} fps  {}  pan {:+.0f}  tilt {:+.0f}{}", smoothedFps,
                                      modeName(controller.mode()), angles.panDeg, angles.tiltDeg,
                                      dryRun ? "  dry" : ""),
            });
            display->show(annotated);
            status.addDisplay(std::chrono::duration<double, std::milli>(Clock::now() - displayNow).count());
            if (display->quitRequested()) {
                break;
            }
        }
    }

    std::cout << "\nStop requested.\n";
    // Objects are destroyed in reverse order of creation: `arm` first (it
    // parks the arm), then the display (window closed), ..., the camera.
    return 0; // `arm` is destroyed here: it parks the arm
}

} // namespace

int main(int argc, char* argv[])
{
    bool dryRun = false;
    DisplayKind displayKind = DisplayKind::None;
    std::string configPath = kDefaultConfigPath;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--dry-run") {
            dryRun = true;
        } else if (arg == "--display") {
            const std::string_view kind = (i + 1 < argc) ? std::string_view(argv[++i]) : "";
            if (kind == "window") {
                displayKind = DisplayKind::Window;
            } else if (kind == "web") {
                displayKind = DisplayKind::Web;
            } else {
                std::cerr << "--display needs 'window' or 'web'\n";
                return 1;
            }
        } else if (arg == "--config") {
            if (i + 1 >= argc) {
                std::cerr << "--config needs a file name\n";
                return 1;
            }
            configPath = argv[++i]; // ++i: the next argument is the file name
        } else if (arg == "--help" || arg == "-h") {
            printUsage(argv[0]);
            return 0;
        } else {
            std::cerr << "Unknown option: " << arg << '\n';
            printUsage(argv[0]);
            return 1;
        }
    }

    try {
        return run(configPath, dryRun, displayKind);
    } catch (const std::exception& e) {
        // By the time we get here, `arm` (if it existed) was already
        // destroyed during stack unwinding, so the arm is parked.
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }
}
