# The display: seeing what the camera sees

This document explains how the program shows the camera image, with the
faces drawn on it, in a window on the computer connected over SSH or in a
web browser (`src/display/`), and why it is built around an **interface**.

---

## 0. Glossary

| Term | What it actually is |
|---|---|
| **X11** (or "X") | An old Linux display protocol: a program sends drawing orders ("show these pixels in a window") to an **X server**, which draws on the screen. |
| **X server** | The program that owns the screen and shows the windows. On a Linux PC running Wayland (GNOME, KDE, Hyprland…), **XWayland** plays this role for X11 programs. |
| **X11 forwarding** | `ssh -X`: the drawing orders of a program running on the Pi travel through the SSH tunnel and are executed by the PC's X server. |
| **`$DISPLAY`** | Environment variable that tells graphical programs where the X server is. `ssh -X` sets it (e.g. `localhost:10.0`); a plain `ssh` leaves it empty. |
| **Event loop** | A window must regularly process its "events" (redraw itself, read keys...). With OpenCV, `cv::waitKey()` does it. |
| **Overlay** | What is drawn **on top of** the image: boxes, crosses, text. |
| **Abstract class** | A class that describes what an object **can do**, without doing it itself. It cannot be instantiated directly. |
| **Virtual function** | A function whose version actually executed depends on the object's **real type**, only known at run time. |
| **Polymorphism** | Using objects of different types through the same interface. |
| **MJPEG** | *Motion JPEG*: a series of JPEG images sent one after the other over a web connection. An alternative to X11 (§7). |

---

## 1. The journey of the image to the screen

```
  Raspberry Pi                                          PC (Linux)
 ┌────────────────────────┐   SSH tunnel (encrypted)   ┌───────────────────────┐
 │ bigbrother             │                            │ XWayland (X server)   │
 │   cv::imshow(image) ───┼──▶ "draw these pixels" ───┼──▶ window on screen    │
 │   (OpenCV → Qt → X11)  │ ◀── keys, clicks ──────────┼──                     │
 └────────────────────────┘                            └───────────────────────┘
```

The program runs **entirely on the Pi**: only the window is on the PC.
Without `ssh -X`, there is nowhere to open a window: the program stops with
a clear message instead of an obscure Qt error.

### The network cost

X11 sends the **raw** image, without video compression:

```
 320 × 240 pixels × 3 bytes (B, G, R)  = 230,400 bytes ≈ 230 KB per image
 × 30 images/s                         ≈ 7 MB/s ≈ 55 Mbit/s

 with scale = 2: 640 × 480 × 3 = 920 KB per image → 4× more: ~28 MB/s
```

It works on a wired local network; over Wi-Fi, it can saturate, hence the
two settings `max_fps` and `scale` (§5).

Tip: `ssh -X -C` enables SSH **compression**. It reduces the volume, but
costs the Pi some CPU: worth trying if the window stutters.

---

## 2. `cv::waitKey`: the window must "breathe"

```cpp
cv::imshow(name_, image);    // prepares the image to show
const int key = cv::waitKey(1);
```

`waitKey(1)` does two things:

1. **processes the window's events** for 1 ms: actually drawing it,
   resizing it, handling clicks. Without this call on every iteration, the
   window stays gray and frozen;
2. **returns the key** pressed during that time (−1 if none).

Hence the keys: **`q`** or **Esc** → `quitRequested()` becomes true, the
loop stops, the arm is parked, just like with Ctrl+C. Closing the window
with its close button does the same (`WND_PROP_VISIBLE` drops to 0).

---

## 3. An interface: the abstract `Display` class

The goal: being able to change the way of displaying (X11 window, MJPEG
web stream, or something else later) **without touching the loop**.

```cpp
class Display {                                  // display.hpp
public:
    virtual ~Display() = default;
    virtual void show(const cv::Mat& image) = 0;
    virtual bool quitRequested() const { return false; }
};

class WindowDisplay final : public Display {     // window_display.hpp
public:
    void show(const cv::Mat& image) override;    // the "X11 window" version
    bool quitRequested() const override;
};
```

```
                 ┌───────────────────┐
  the loop ────▶ │  Display          │  "can show an image"
  only knows     │  show() = 0       │
  this           └─────────▲─────────┘
                           │ inherits from
             ┌─────────────┴──────────────┐
   ┌─────────┴─────────┐        ┌─────────┴─────────┐
   │ WindowDisplay     │        │ MjpegDisplay      │
   │ show(): imshow    │        │ show(): encodes   │
   │ (X11 window)      │        │ JPEG, sends over  │
   └───────────────────┘        │ HTTP (§7)         │
                                └───────────────────┘
```

The keywords, one by one:

- **`virtual`**: when the loop calls `display->show(image)`, C++ looks at
  the **real type** of the pointed object (here `WindowDisplay`) and calls
  **its** version of `show`. That is polymorphism.
- **`= 0`**: a **pure virtual** function, with no code in `Display`. Each
  concrete type **must** provide it. A class that contains one is
  **abstract**: a `Display` cannot be created on its own.
- **`override`**: "this function replaces the parent's one". If the
  signature is wrong (a typo, a forgotten `const`), the compiler refuses it,
  instead of silently creating **another** function that would never be
  called.
- **`final`**: nobody can inherit from `WindowDisplay`.
- **The virtual destructor**: the loop holds a `std::unique_ptr<Display>`
  that points to a `WindowDisplay`. When it is destroyed, `~WindowDisplay()`
  (which closes the window) must run. Without `virtual` on `Display`'s
  destructor, only `~Display()` would be called: the window would never be
  closed (and it is undefined behavior in C++).
- **`protected` constructor**: only the children can build the `Display`
  part of an object.

In the loop:

```cpp
std::unique_ptr<Display> display;                         // empty = no display
if (showDisplay) {
    display = std::make_unique<WindowDisplay>(config.display);
}
...
if (display) {                                            // only if requested
    display->show(annotated);
}
```

By default, the pointer is **empty**: the program stays entirely headless,
as required (it must run on the Pi with nobody connected).

---

## 4. Drawing, separate from displaying: `drawOverlay`

What is drawn does not depend on **where** the image goes. The drawing is
therefore in a separate function (`overlay.{hpp,cpp}`), reusable by any
`Display`, and by `face_test`.

```
 ┌──────────────────────────────────────┐
 │        0.91                          │
 │       ┌───────┐   ← FOLLOWED face (green): box, 5 points, score
 │       │ •   • │
 │  ┌──┐ │   •   │
 │  │  │ │ •   • │   ← another face (gray)
 │  └──┘ └───────┘
 │          ╱       ← green line: image center → face center
 │       ┌┼┐       = the error the controller wants to cancel
 │       └┼┘  ← red cross (center) inside the yellow rectangle (dead zone)
 │                                      │
 │ 31 fps  tracking  pan +4  tilt -1    │ ← status
 └──────────────────────────────────────┘
```

**The yellow rectangle** is the dead zone (`dead_zone_deg`) converted into
pixels by the controller (`Controller::deadZonePixels()`). When the face
center is inside it, the arm stops moving. Handy for tuning: with 1°, it is
about ±6 pixels.

### Why draw on a copy

```cpp
frame.copyTo(annotated);        // copy (~0.1 ms for 230 KB)
drawOverlay(annotated, ...);
```

`frame` **shares its memory** with the camera's mailbox (`camera.md` §6).
Drawing directly on it would modify an image that is not entirely ours. The
copy into `annotated` (reused on every iteration, without a new allocation)
avoids this trap.

---

## 5. The settings (`[display]` in the TOML) and the command line

```bash
./build/bigbrother --display window             # tracking + X11 window
./build/bigbrother --display window --dry-run   # window, servos still
./build/bigbrother --display web                # tracking + browser stream (§7)
```

| Key | Default | Role |
|---|---|---|
| `max_fps` | 0 | maximum number of images shown per second; **0 = all** (the smoothest) |
| `scale` | 1.0 | size of the displayed image = 320×240 × scale |
| `web_port` | 8080 | port of the web server (`--display web`) |
| `web_allow_network` | false | `false`: only reachable through an SSH tunnel; `true`: the whole local network, **without a password** |
| `jpeg_quality` | 80 | JPEG quality, 1–100 |

`--display` is a command-line option, not a setting of the file: it depends
on **how you are connected** to the Pi that day.

### Testing `ssh -X` (for `--display window`)

```bash
# on the PC
echo $DISPLAY                 # :0 or :1 → an X server (or XWayland) is running
                              # xauth is needed: Arch: pacman -S xorg-xauth
                              #                  Debian/Ubuntu: apt install xauth
ssh -X <user>@<pi-ip>
# on the Pi
echo $DISPLAY                 # localhost:10.0 → -X worked (empty = failed)
```

| Symptom | Fix |
|---|---|
| `$DISPLAY` empty on the Pi | `xauth` missing on the PC, or try `ssh -Y` |
| Qt error `BadAccess` / `MIT-SHM` | `QT_X11_NO_MITSHM=1 ./build/bigbrother --display window` |
| Slow or stuttering window | `ssh -X -C` (compression), or `max_fps = 15` |

### The cost, measured live

With `--display`, the terminal's status line shows the time spent
displaying:

```
 31.9 fps | detect 24.3 ms | ... | tracking | display 3.1 ms (32 fps)
```

The display time is taken **inside the loop**, so from the tracking:
detection takes ~24 ms and an image arrives every ~31 ms. If
`detect + display` exceeds the period of one image, the tracking fps drop.
In that case: lower `max_fps` (e.g. 15) to show only one image out of two,
without slowing the tracking down.

---

## 6. Why the display stays in the single loop

The display stays in **a single loop** (no extra threads) as long as
measurements show no problem. If the display slowed the tracking down too
much, even with a low `max_fps`, the next solution would be to move it to a
separate **thread**, which would show the latest annotated image while the
loop carries on. It is only worth doing if the numbers justify it.

---

## 7. The web stream: MJPEG (`--display web`)

```
  Raspberry Pi                                        PC (or phone)
 ┌─────────────────────────────┐   HTTP (network)    ┌──────────────────────────┐
 │ bigbrother --display web    │                     │ browser                  │
 │  image → JPEG (~12 KB) ─────┼──▶ JPEG, JPEG, ... ─┼──▶ http://localhost:8080 │
 │  small hand-written web     │                     │    = live video          │
 │  server (sockets)           │                     │                          │
 └─────────────────────────────┘                     └──────────────────────────┘
```

### 7.1 Network glossary

| Term | What it actually is |
|---|---|
| **Socket** | The network equivalent of `/dev/i2c-1`: a file descriptor you read from (`recv`) and write to (`send`), but towards another program, possibly on another machine. |
| **TCP** | A reliable "pipe" between two programs: all the bytes arrive, in order. HTTP runs on top of it. |
| **IP address** | The number of a machine on the network (e.g. `192.168.1.110`). `127.0.0.1` (*localhost*) = "this very machine". |
| **Port** | The number of a program on a machine (e.g. `8080`). A connection targets "IP + port". |
| **HTTP** | The language of browsers: a text request ("`GET /stream`"), then a text response (headers) followed by the data. |
| **JPEG** | A lossy image compression: 230 KB → ~12 KB here. |
| **MJPEG** | A special HTTP response (`multipart/x-mixed-replace`): a series of JPEGs, each one **replacing** the previous one → the browser shows a video. |
| **SSH tunnel** (`ssh -L`) | SSH carries a connection from a port of the PC to a port of the Pi, inside the encrypted connection. |

### 7.2 Who can see the stream (`web_allow_network`)

```
 web_allow_network = false (default): the server listens on 127.0.0.1 (the Pi itself)

   PC                                  Raspberry Pi
   browser ─────▶ localhost:8080 ═══ encrypted SSH tunnel ═══▶ 127.0.0.1:8080 bigbrother
                  (on the PC)         ssh -N -L 8080:localhost:8080 <pi>

   another Wi-Fi device ──▶ <pi-ip>:8080 ──✘ refused (nobody listens there)


 web_allow_network = true: the server listens on 0.0.0.0 (every interface)

   any device on the network ──▶ http://<pi-ip>:8080 ──✔
   (handy from a phone, but WITHOUT a password)
```

The tunnel command, to run **on the PC** (in addition to, or instead of,
the usual SSH session):

```bash
ssh -N -L 8080:localhost:8080 <user>@<pi-ip>
#   -L 8080:localhost:8080 : "port 8080 of my PC leads to port 8080 of the Pi"
#   -N                     : does not open a shell, only does the tunnel
```

then open `http://localhost:8080` in the browser.

### 7.3 The HTTP exchange, byte by byte

The browser asks for the page:

```
 GET / HTTP/1.1\r\n                 ← "give me /"
 Host: localhost:8080\r\n
 ...\r\n
 \r\n                               ← empty line = end of the request
```

The server sends back a small HTML page that contains `<img src="/stream">`.
The browser then asks for `/stream`, and receives, **endlessly**:

```
 HTTP/1.1 200 OK\r\n
 Content-Type: multipart/x-mixed-replace; boundary=frame\r\n
 \r\n
 --frame\r\n                        ← separator
 Content-Type: image/jpeg\r\n
 Content-Length: 12500\r\n
 \r\n
 <12,500 bytes of JPEG>\r\n
 --frame\r\n                        ← next image, which replaces the previous one
 ...
```

`\r\n` = carriage return + line feed, the line ending required by HTTP. Any
other address gets a `404 Not Found` response.

### 7.4 The server's steps (`MjpegDisplay` constructor)

```
 socket()   → creates the TCP socket
 bind()     → attaches it to an address + a port (127.0.0.1 or 0.0.0.0, port 8080)
 listen()   → starts accepting connections
 (thread)   → accept() each new browser; one thread per browser
```

- **`htonl` / `htons`** (*host to network long/short*): on the network,
  numbers are written **most significant byte first**. The Pi's processor
  does the opposite: these functions swap the bytes. It is the same idea as
  the PCA9685's L/H registers (`pca9685.md` §6), but in the other order.
- **`SO_REUSEADDR`**: without it, Linux keeps the port reserved for about a
  minute after the program stops, and restarting it right away would give
  "address already in use".
- **A port already taken** by another program gives a clear error:
  `web display: cannot use port 8080 (already used by another program?)`.

### 7.5 The threads: the loop never waits for the network

The network can be slow or block (a phone on weak Wi-Fi). The tracking loop
must **never** wait for it. Hence three kinds of threads:

```
 main loop                    mailbox                        client threads
 ─────────                    ───────                        ──────────────
 show(image):                 ┌──────────────────┐          browser 1:
   nobody watching?           │ latest_ (JPEG)   │◀── reads ─ waits for a new image,
     → return (free)          │ frameId_         │            sends it (send)
   encode JPEG (~3 ms) ─────▶ │ mutex_           │◀── reads ─ browser 2: same
   drop off, ring ────────────│ newFrame_ (cv)   │
                              └──────────────────┘
                                                   server thread: accept()
                                                   the new browsers
```

It is **the same pattern as the camera** (`camera.md` §5), in the other
direction: the loop **produces**, the client threads **consume**.
Differences:

- **`notify_all`** instead of `notify_one`: there can be several browsers,
  they all need waking up.
- **`std::shared_ptr<const Jpeg>`**: each client keeps "its" JPEG alive
  while sending it, even if the loop has already replaced it in the mailbox.
  The JPEG is freed automatically when nobody uses it anymore (like
  `cv::Mat`'s reference counting).
- **Sending happens outside the lock**: a slow browser blocks neither the
  loop nor the other browsers.
- **Encoding only happens when someone is watching**: the `viewers_` counter
  (a `std::atomic<int>`) is incremented by each client that is streaming.
  `CountGuard` (RAII) decrements it however the stream ends.

### 7.6 Stopping threads cleanly: `std::jthread` and `stop_token`

`std::jthread` (C++20) is a thread that, **when destroyed**, requests a stop
and then **waits** for the thread to finish (*join*). The thread receives a
`std::stop_token` that it checks:

```cpp
while (!stop.stop_requested()) { ... }
```

To never stay blocked without looking at this token:
- the server waits for connections with `poll()`, **at most 200 ms**;
- the clients wait for an image with `condition_variable_any::wait_for(...,
  stop, ...)`, which also wakes up when a stop is requested;
- each client socket has a 2 s send and receive timeout (`SO_SNDTIMEO`,
  `SO_RCVTIMEO`): a frozen browser does not block the shutdown.

`server_` is declared **last** in the class: members are destroyed in
reverse order, so the thread is stopped **before** the mutex and the mailbox
it uses disappear. Measured: Ctrl+C with a browser connected → stopped in
**0.2 s**.

### 7.7 The SIGPIPE trap

When writing to a socket whose browser tab has been **closed**, Linux sends
the **SIGPIPE** signal, whose default action is to **kill the program**
(without parking the arm!). Hence the `MSG_NOSIGNAL` flag on every
`send()`: the send simply fails, the client thread ends, and the rest
carries on.

### 7.8 Measurements

| | X11 (`window`) | MJPEG (`web`) |
|---|---|---|
| Size per image | ~230 KB (raw) | **~12.5 KB** (JPEG quality 80) |
| Network at 32 fps | ~7 MB/s | **~0.4 MB/s** (~18× less) |
| Cost in the loop | drawing + X11 sending | drawing + encoding **~3 ms** (only when someone watches) |
| On the PC | `ssh -X` | a browser (+ an SSH tunnel by default) |
| Keys (q, Esc) | yes | no (Ctrl+C in the terminal) |
| Viewers | 1 | up to 4 |

Enlarging the image: with the web stream, **the browser** enlarges it (the
page stretches it to the window size), **without a single extra byte** on
the network. So keep `scale = 1` for the web.
