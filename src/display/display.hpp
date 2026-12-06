#pragma once

#include <opencv2/core.hpp>

namespace bigbrother {

// Settings shared by every kind of display.
struct DisplayConfig {
    // At most this many images shown per second; 0 = every camera image.
    // Lower it if showing images slows the tracking loop down too much.
    double maxFps = 0.0;
    // Shown size = image size * scale. Over SSH X11 forwarding the enlarged
    // image is what travels on the network: scale 2 = 4x more data.
    double scale = 1.0;

    // --- Web stream only (--display web) ---
    // TCP port of the small web server: http://<host>:<port>
    int webPort = 8080;
    // false: only reachable from the Pi itself, i.e. through an SSH tunnel
    //        (ssh -L 8080:localhost:8080 <pi>) -> nobody else can watch.
    // true:  reachable by any device on the local network (no password!).
    bool webAllowNetwork = false;
    // JPEG compression quality, 1..100: higher = nicer but heavier images.
    int jpegQuality = 80;
};

// Interface ("abstract class") of every way to show the camera images:
// an X11 window (WindowDisplay) or an MJPEG web stream (MjpegDisplay). The main loop only
// knows this interface, so the actual kind of display can change without
// touching the loop.
class Display {
public:
    // Virtual destructor: the loop holds a Display pointer to, say, a
    // WindowDisplay. Deleting it through that pointer must run
    // ~WindowDisplay() too, which only happens if the destructor is virtual.
    virtual ~Display() = default;

    // Shows one image (already annotated).
    // "= 0": pure virtual, no code here; each concrete display provides it.
    virtual void show(const cv::Mat& image) = 0;

    // True once the user asked to quit from the display (key, closed window).
    [[nodiscard]] virtual bool quitRequested() const { return false; }

protected:
    // Only concrete displays can be built (Display alone is not a display).
    Display() = default;
    Display(const Display&) = delete;
    Display& operator=(const Display&) = delete;
};

} // namespace bigbrother
