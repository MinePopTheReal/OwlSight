*Personal project by tmalpert.*

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/assets/logo/owl_logo_white.svg">
    <img src="docs/assets/logo/owl_logo.svg" width="180" alt="OwlSight logo: an owl whose right eye is a camera lens">
  </picture>
</p>

<h1 align="center">OwlSight</h1>

<p align="center"><i>A 3D-printed robot arm that follows your face.</i></p>

## Table of contents

- [Description](#description)
  - [Project history](#project-history)
- [System Architecture](#system-architecture)
- [Hardware](#hardware)
  - [Components](#components)
  - [Wiring](#wiring)
- [Implementation](#implementation)
  - [Camera capture](#camera-capture)
  - [Face detection and selection](#face-detection-and-selection)
  - [Control law](#control-law)
  - [Servo driver](#servo-driver)
  - [Display](#display)
- [Performance Analysis](#performance-analysis)
- [Design Decisions](#design-decisions)
- [Challenges Faced](#challenges-faced)
- [Instructions](#instructions)
- [Example Usage](#example-usage)
- [Configuration](#configuration)
- [General Software Architecture](#general-software-architecture)
- [Documentation](#documentation)
- [Resources](#resources)

## Description

OwlSight is a small 3D-printed robot arm with a camera at its end that
**follows a human face**. A neural network finds the faces in each image,
and two servo motors turn the camera (left/right and up/down) to keep the
followed face in the center of the picture.

> **Why an owl?** An owl cannot move its eyes in their sockets: to look at
> something, it has to turn its whole head. The camera of this arm is in
> the same situation. It is fixed, so to follow a face, the whole "head"
> turns while the base stays still. In the logo, one of the owl's eyes is
> a camera lens.

The project runs on a **Raspberry Pi 4** and is written in **C++20**, with
a clean architecture, a time-aware controller, and hand-written low-level
code (I2C servo driver, libcamera capture, HTTP video server) to learn how
things work underneath.

Main features:

- real face detection with the **YuNet** neural network (not a color or
  shape threshold), ~24 ms per image on the Pi's CPU;
- stays **locked on the same person** when several faces are visible;
- **time-aware P controller** (same behavior at 30 or 60 fps) with
  smoothing, dead zone, speed limit, coasting through blurred images and a
  slow return to the center when nobody is there;
- **optional live view**: a window over SSH X11 forwarding, or a video
  stream in any web browser;
- everything tunable in a commented **TOML** file, no recompilation;
- **dry-run mode** (everything runs, the servos never move) and a clean
  stop on `Ctrl+C`: the arm always goes back to its rest position.

### Project history

This is the **third and final version** of this project, previously
called *BigBrother*. I had already built it twice in Python:

1. **The first version** was really bad: I had just learned Python and only
   knew the basics.
2. **The second version** was written later, with more knowledge, but it
   was still not good: no real architecture, a controller that depended on
   the frame rate, hardware initialized as a side effect of imports...

I wanted to publish this project anyway, so I rewrote it one last time. As
I was tired of rebuilding the same thing, I relied heavily on
**Claude Code** for this version (see the [Disclaimer](#disclaimer)).
Switching to C++ also meant going much lower: talking to the PCA9685 over
I2C myself, understanding how its internal clock turns into the pulses that
drive the motors, how the camera hands its buffers over, how threads
share data... It was far more interesting than the first two times, and I
learned a lot.

### Project Preview

<p align="center">
  <img src="docs/assets/owlsight_arm.jpg" width="50%" alt="The OwlSight arm: a camera on two servos, mounted above the Raspberry Pi and the PCA9685 board">
</p>

## System Architecture

```mermaid
%%{init: {'theme': 'base', 'themeVariables': {'lineColor': '#3b82f6', 'edgeLabelBackground': '#ffffff'}}}%%
flowchart LR
    classDef hw fill:#1e1e2f,color:#fff,stroke:#ffffff
    classDef sw fill:#3b82f6,color:#fff,stroke:#1e3a8a
    classDef opt fill:#f59e0b,color:#fff,stroke:#92400e

    sensor["Camera<br/>OV5647"]:::hw
    subgraph LOOP["Main loop (one thread)"]
        cam["Camera<br/>latest image"]:::sw
        det["FaceDetector<br/>YuNet: all faces"]:::sw
        trk["FaceTracker<br/>the followed face"]:::sw
        ctl["Controller<br/>angle step (dt)"]:::sw
        arm["Arm<br/>Servo → Pca9685"]:::sw
        cam --> det --> trk --> ctl --> arm
    end
    servos["PCA9685 + 2 servos"]:::hw
    disp["Display (optional)<br/>X11 window or web stream"]:::opt

    sensor -->|"libcamera thread:<br/>latest image only"| cam
    arm -->|"I2C"| servos
    servos -.->|"the camera moves<br/>with the arm"| sensor
    trk --> disp
```

On every image:

1. **Camera** hands over the latest image (libcamera fills it from its own
   thread);
2. **FaceDetector** returns every face (box, 5 landmarks, score);
3. **FaceTracker** picks the face to follow;
4. **Controller** turns the pixel error (face center − image center) into
   a small angle step, using the time elapsed since the previous image;
5. **Arm** applies the step to the servos through the PCA9685;
6. optionally, the image is annotated and sent to a **Display**.

The loop is **closed**: the camera is carried by the arm, so every move
changes the next image.

## Hardware

| Component    | Details                                                                       |
|--------------|-------------------------------------------------------------------------------|
| Computer     | Raspberry Pi 4                                                                |
| Camera       | CSI camera module with an OV5647 sensor (Pi Camera v1 compatible)             |
| Servo driver | PCA9685 board (16 PWM channels, I2C address `0x40`)                           |
| Servos       | 2 × Miuzei servos, 180° over 500–2500 µs: pan on channel 1, tilt on channel 0 |
| Power        | a **separate 5 V USB source** for the servos (power bank or USB charger)      |
| Frame        | 3D-printed parts, files in [`3D_models/`](./3D_models/) (STL and STEP)        |

### Components

The parts I used, with the links where I bought them:

| Component | Qty | Role in the project | Link |
|---|---|---|---|
| Raspberry Pi 4 Model B (8 GB) | 1 | runs everything: capture, detection, control | [Amazon](https://www.amazon.fr/dp/B09TTKT94J) |
| OV5647 camera module (M12 lens) | 1 | the eye of the arm | [Amazon](https://www.amazon.fr/dp/B07G9VLPZH) |
| CSI ribbon cable, 50 cm | 1 | links the camera to the Pi; long enough to follow the arm's moves | [Amazon](https://www.amazon.fr/dp/B01MU2HAOM) |
| Miuzei 180° all-metal servos | 2 | pan (left/right) and tilt (up/down) | [Amazon](https://www.amazon.fr/dp/B0C1TXW74L) |
| PCA9685 16-channel PWM board | 1 | generates the servo pulses, driven by the Pi over I2C | [Amazon](https://www.amazon.fr/dp/B072N8G7Y9) |
| Female-female jumper wires | 4 | Pi GPIO → PCA9685 (3.3 V, SDA, SCL, GND) | [Amazon](https://www.amazon.fr/dp/B074P726ZR) |
| USB cable with open ends | 1 | servo power: plugged into a USB 5 V source, its bare wires go to the PCA9685's power terminal (V+ / GND); see the note below | [Amazon](https://www.amazon.fr/dp/B0D2VMSMGC) |
| Standoffs and screws | – | hold the 3D-printed plates above the Pi | [Amazon](https://www.amazon.fr/dp/B09P8VB2G4) |
| 3D-printed frame | 1 | base plate, servo brackets, camera holder | [`3D_models/`](./3D_models/) |
| Small screws | – | fix the Pi, the servo brackets and the PCA9685 to the frame | – |
| microSD card | 1 | holds Raspberry Pi OS | – |
| Raspberry Pi power supply | 1 | USB-C, 5 V 3 A (the official Pi 4 supply, for example) | – |
| 3D printer | – | to print the frame (or a printing service) | – |

The last four lines have no link: I already had them.

> **About the servo power source:** the USB cable needs something to plug
> into. I used a power bank I already had, and it is not ideal: many power
> banks **switch themselves off** when the current drawn stays low for a
> while (servos holding still draw very little), and the servos then stop
> responding. A **USB wall charger** (5 V, 3 A or more) avoids that.

> **Tip:** prefer **brass** (or at least steel) standoffs. The plastic ones
> I used work, but their thread strips easily if they are tightened too
> hard.

### Wiring

```
 Raspberry Pi 4                       PCA9685                       Servos
 ┌──────────────────┐                ┌──────────────────┐
 │ pin 1   3.3 V ───┼────────────────┼── VCC (logic)    │
 │ pin 3   SDA   ───┼────────────────┼── SDA            │   channel 0 ──── tilt servo
 │ pin 5   SCL   ───┼────────────────┼── SCL            │   channel 1 ──── pan servo
 │ pin 6   GND   ───┼───────┬────────┼── GND            │
 │ CSI ── camera    │       │        │  V+ (servo power)│
 └──────────────────┘       │        └────────┬─────────┘
                            │                 │
                            │   ┌─────────────┴───┐
                            └───┤ GND   5 V    +  │  separate servo power supply
                                └─────────────────┘
```

> **Important:** the servos must **not** be powered by the Pi's 5 V pin:
> they draw too much current and would make the Pi reboot. Use a separate
> supply, and **connect its ground to the Pi's ground** (common GND),
> otherwise the PWM signals have no reference.

## Implementation

### Camera capture

The camera is driven directly with **libcamera** from C++ (no GStreamer, no
extra process), the lightest option on the Pi.

- 320×240, format `RGB888` (which is stored as **B, G, R** bytes: exactly
  OpenCV's order, so no color conversion);
- 4 buffers rotate between libcamera and the program; their memory is made
  readable once with `mmap`;
- libcamera delivers images from **its own thread**: each image is copied
  into a shared slot that holds **only the latest image** (protected by a
  mutex, with a condition variable to wake up the main loop). A new image
  replaces the previous one, so the main loop always works on the most
  recent image and never falls behind on a queue of old ones;
- frame rate between **30 and 60 fps**: libcamera slows down to expose
  longer when it is dark.

### Face detection and selection

- **YuNet** (`cv::FaceDetectorYN`, OpenCV 4.10), fp32 model from
  [opencv_zoo](https://github.com/opencv/opencv_zoo), score threshold 0.75,
  NMS 0.3, 4 threads;
- the detector is **stateless**: it returns all faces, best score first;
  boxes are clamped to the image, but the face center is computed from the
  raw box (better estimate for a face cut by the border);
- the **tracker** picks the face to follow: the **largest** one at first,
  then the one **nearest to the previous position**, so the arm does not
  jump from one person to another. A loss shorter than 0.5 s keeps the lock.

### Control law

The controller is **pure computation** (it never touches the hardware):

```
 pixel error → degrees (field of view) → smoothing → dead zone → × Kp → speed limit → × dt → angle step
```

- **Proportional (P) control, time-aware:** the output is a *speed*
  (`Kp × error`, in °/s) multiplied by `dt`, the time since the previous
  image. The arm therefore moves the same way at 30 or 60 fps (the Python
  version corrected once per image, so it was twice as aggressive at 60 fps);
- **exponential smoothing** of the error (`α = 1 − e^(−dt/τ)`) to remove
  the jitter of the detection boxes;
- **soft dead zone**: small errors are ignored, without a jump at the edge;
- **speed limit**, then the servos clamp to their calibrated travel;
- when the face is lost: **coasting** (keep the last speed, slowing down
  to 0 over 0.2 s, useful when motion blur hides the face for a few
  images), then **hold** still, then **return to the center** after 3 s.

### Servo driver

The PCA9685 driver is **hand-written** on top of Linux's I2C interface
(`/dev/i2c-1` + `ioctl`), in three layers:

| Layer       | Role                                                                     |
|-------------|--------------------------------------------------------------------------|
| `I2cDevice` | owns the file descriptor (RAII), reads/writes registers                  |
| `Pca9685`   | 50 Hz PWM (prescaler 121), pulse widths in µs → 12-bit ticks             |
| `Servo`     | logical angles: 0° = straight ahead, + = right/up, calibrated and clamped |

Every servo has a **calibration** (center pulse, direction, travel limits)
measured with an interactive tool and stored in the TOML file. Any pulse
outside 500–2500 µs is refused.

### Display

The program is **headless by default**. Two optional displays sit behind
the same `Display` interface, so the loop does not know which one it uses:

| `--display` | How                                                             | Network        |
|-------------|-----------------------------------------------------------------|----------------|
| `window`    | `cv::imshow` window over **SSH X11 forwarding** (`ssh -X`)      | ~230 KB/image  |
| `web`       | hand-written **HTTP server** streaming MJPEG to any browser     | ~12.5 KB/image |

The overlay shows the followed face (green), the other faces (gray), the
image center, the dead zone and the current mode. The web stream is
**only reachable from the Pi itself by default** (watched through an SSH
tunnel), runs in its own threads so a slow browser never slows the
tracking down, and only encodes JPEGs while someone is watching.

## Performance Analysis

> **note:** measured on a Raspberry Pi 4, at 320×240.

| Step                                  | Time / rate                                      |
|---------------------------------------|--------------------------------------------------|
| Face detection (YuNet fp32, 4 threads) | ~24 ms per image                                 |
| Camera                                | ~32 fps in a dark room (sensor maximum: 58.9 fps) |
| Whole loop                            | follows the camera rate (~32 fps in a dark room) |
| JPEG encoding (web stream)            | ~3 ms per image, only while someone watches      |
| Stop on `Ctrl+C`                      | < 0.2 s, then 1 s to park the arm                |

| Model                       | Time per image | Note                                       |
|-----------------------------|----------------|--------------------------------------------|
| YuNet fp32                  | ~24 ms         | **chosen**                                 |
| YuNet int8                  | ~24 ms         | same speed on the Pi, slightly less precise |
| YuNet int8bq (Python version) | —            | does not load with OpenCV 4.10             |

Controller tuning, simulated with a 2-image delay:

| Kp (1/s) | Smoothing τ | Lag behind a face moving at 20 °/s | Overshoot on a sudden 15° jump |
|----------|-------------|------------------------------------|--------------------------------|
| 3        | 0.10 s      | 6.3°                               | 0.7°                           |
| 6        | 0.04 s      | 2.5°                               | 1.9°                           |
| 8        | 0.04 s      | 1.6°                               | 3.6°                           |

>**note:** a P controller always lags behind a moving target by about
>`speed / Kp`: a higher gain follows better but overshoots more on sudden
>moves. The shipped configuration uses Kp = 10, tuned on the real arm.

## Design Decisions

- **C++ rewrite of a working Python version.** The Python version worked
  but mixed hardware initialization, configuration and logic. The rewrite
  separates them into independent modules (camera, detection, control,
  hardware, display, config) built as separate CMake libraries.

- **YuNet rather than Haar cascades.** Haar cascades are faster but miss
  profiles and badly lit faces. YuNet is a small neural network that stays
  real-time on the Pi's CPU (~24 ms) and gives a confidence score.

- **libcamera directly rather than GStreamer or a subprocess.** Lowest
  resource usage: no pipeline, no extra process, direct access to the
  image buffers.

- **A single main loop.** Only libcamera's callback and the web server run
  in other threads, and they only exchange "the latest image" through a
  one-image shared slot. A multi-threaded pipeline would add complexity for no measured
  gain (the loop already follows the camera rate).

- **The controller works in degrees and with `dt`.** Converting pixels to
  degrees through the field of view makes the gain independent of the
  distance of the face (the Python version needed a size-dependent gain),
  and multiplying by `dt` makes it independent of the frame rate.

- **Hand-written PCA9685 driver and HTTP server.** Both are small enough
  to write without a library, and writing them was a learning goal.

- **TOML configuration, read once.** A human-friendly format with
  comments. Only the config module knows TOML; the other modules receive
  plain C++ structures. A typo in a key gives a warning with the line
  number; a wrong value stops the program with the line number.

- **The arm is always parked.** The arm is owned by a RAII object whose
  destructor centers the servos and releases them, so it happens on a
  normal stop, on `Ctrl+C`/`SIGTERM` (caught by a signal handler that only
  sets an atomic flag), and when an exception is thrown.

## Challenges Faced

| Issue | Root cause | Fix |
|---|---|---|
| The YuNet model of the Python version would not load | Its block-quantized INT8 format is not supported by OpenCV 4.10 | Benchmark the alternatives: the fp32 model is as fast on the Pi, so it replaced it |
| Calibrated servo limits were wrong | The calibration tool's own 500–2500 µs safety clamp was mistaken for the frame's limits, and the µs-per-degree value was wrong | Warn when a limit equals a safety bound; use the measured 2000 µs / 180° |
| `ERROR ... queueRequest()` when stopping the camera | Race: libcamera's thread gave a buffer back while the main thread was stopping the camera | A flag under the same mutex stops the requeuing; the mutex is released before `stop()` to avoid a deadlock |
| First tracking runs "much too sluggish" | A P controller lags a moving target by `speed / Kp`, and the 0.1 s smoothing added more delay than the camera itself | Higher gain, shorter smoothing (see [Performance Analysis](#performance-analysis)) |
| The arm lost the face during fast moves, although it stayed in the image | **Motion blur**: in dim light the exposure gets long, and the arm's own motion blurs the whole image | Coasting: keep moving briefly when the face is lost instead of stopping (and more light) |
| A wrong servo calibration was accepted in `--dry-run` | The check lived in the `Servo` constructor, and no `Servo` is created in dry-run mode | Move it into a function also called when the config file is loaded |
| Possible crash when a browser tab is closed | Writing to a closed socket raises `SIGPIPE`, which kills the program by default (without parking the arm) | `send(..., MSG_NOSIGNAL)` and 2 s socket timeouts |

## Instructions

### Prerequisites

- Raspberry Pi 4 with Raspberry Pi OS (Debian 13 "trixie" or newer)
- I2C enabled: `sudo raspi-config` → *Interface Options* → *I2C*
- Packages:

```bash
sudo apt install build-essential cmake pkg-config i2c-tools \
    libopencv-dev libcamera-dev libtomlplusplus-dev
```

Check that the PCA9685 is seen on the I2C bus (address `40`):

```bash
i2cdetect -y 1
```

### Installation

```bash
git clone <repository-url>
cd OwlSight
cmake -S . -B build
cmake --build build
```

All programs are then in `build/` and must be **run from the repository
root** (the model and config paths are relative to it).

### Programs

| Program           | Description                                                                    |
|-------------------|--------------------------------------------------------------------------------|
| `bigbrother`      | The face-tracking program                                                      |
| `servo_calibrate` | Moves one servo by hand (arrow keys): used to assemble the arm, check its mechanical limits and calibrate it; prints a TOML block to paste |
| `servo_test`      | Moves each servo a few degrees, checks the clamping, then parks the arm        |
| `camera_test`     | Captures for 5 s, prints the real frame rate and saves an image                |
| `face_test`       | Camera + detection + tracking, prints the face position and saves an annotated image |

### Calibration (once, and when assembling the arm)

`servo_calibrate` is also the tool to use **while assembling the arm**:
before fixing a servo horn or a 3D-printed part, move the servo slowly to
each side by hand and check where it hits its own mechanical stop or where
the frame blocks it. The safe travel is the smaller of the two, and it is
what the limits in the config must describe (a servo pushing against a
stop heats up and can break the part or its gears).

With the servo power supply on, for each servo:

```bash
./build/servo_calibrate 1     # pan  (channel 1)
./build/servo_calibrate 0     # tilt (channel 0)
```

Move the servo with the arrow keys, mark the center (`c`), the negative
limit (`n`: left / down) and the positive limit (`p`: right / up), then quit
(`x`). Paste the printed block into `config/bigbrother.toml` as
`[servos.pan]` or `[servos.tilt]`, and check with `./build/servo_test`.

## Example Usage

Check everything without moving the arm:

```sh
./build/bigbrother --dry-run
```

Track for real (servo power supply on), stop with `Ctrl+C`:

```sh
./build/bigbrother
```

Watch the camera in a web browser. On the Pi:

```sh
./build/bigbrother --display web
```

then on your computer, open an SSH tunnel and browse to
`http://localhost:8080`:

```sh
ssh -N -L 8080:localhost:8080 <user>@<pi-address>
```

Or in a window, if your computer runs an X server (Linux):

```sh
ssh -X <user>@<pi-address>
./build/bigbrother --display window      # q or Esc in the window to quit
```

Once per second, the terminal shows what is happening:

```
 31.9 fps | detect 24.3 ms | face error ( +11,  -2) px | pan   +4.2° tilt   -1.0° | tracking
```

| Mode        | Meaning                                                   |
|-------------|-----------------------------------------------------------|
| `tracking`  | a face is visible, the arm follows it                     |
| `coasting`  | the face was just lost, the arm keeps going and slows down |
| `holding`   | no face for less than 3 s, the arm waits                  |
| `returning` | no face for 3 s, the arm goes back to the center          |

## Configuration

Everything is set in [`config/bigbrother.toml`](./config/bigbrother.toml)
(another file can be given with `--config <file>`). The file is read once
at startup: edit it, then restart the program.

- a **missing key** takes its default value, except the servo calibration
  (`[servos.pan]`, `[servos.tilt]`), which is required;
- an **unknown key** (probably a typo) is ignored, with a warning giving
  its line number;
- a **wrong type, an invalid value or a syntax error** stops the program
  with the file and line number.

Main keys (see [`docs/config.md`](./docs/config.md) for all of them):

|             Key             |  Type   | Value in the file |  Allowed  |                          Meaning                          |
|-----------------------------|---------|-------------------|-----------|-----------------------------------------------------------|
| `controller.gain`           | float   | `10.0`            | ≥ 0       | Kp (1/s): higher follows faster but overshoots more       |
| `controller.smoothing_s`    | float   | `0.03`            | ≥ 0       | Smoothing of the face position: calmer but more delay     |
| `controller.dead_zone_deg`  | float   | `2.0`             | ≥ 0       | Errors below this are ignored (no jitter around the center) |
| `controller.max_speed_deg_per_s` | float | `90.0`       | > 0       | Rotation speed limit while tracking                       |
| `controller.coast_time_s`   | float   | `0.2`             | ≥ 0       | Keeps moving this long when the face is lost (0 = off)    |
| `controller.return_home_after_s` | float | `3.0`        | ≥ 0       | No face for this long: back to the center                 |
| `detector.score_threshold`  | float   | `0.75`            | 0 to 1    | Minimum confidence of a face                              |
| `tracker.forget_after_ms`   | integer | `500`             | ≥ 0       | Lost this long: choose a new face                         |
| `camera.min_fps` / `max_fps`| float   | `30` / `60`       | > 0       | Frame rate range                                          |
| `display.max_fps`           | float   | `0`               | ≥ 0       | Images shown per second (0 = all)                         |
| `display.web_port`          | integer | `8080`            | 1 to 65535 | Port of the web stream                                   |
| `display.web_allow_network` | boolean | `false`           |           | `true`: any device on the network can watch, no password  |
| `display.jpeg_quality`      | integer | `80`              | 1 to 100  | JPEG quality of the web stream                            |

## General Software Architecture

```mermaid
%%{init: {'theme': 'base', 'themeVariables': {'lineColor': '#3b82f6'}}}%%
flowchart LR
    classDef default fill:#3b82f6,stroke:#1e3a8a,stroke-width:2px,color:#ffffff
    toml["config/bigbrother.toml"] -->|loadConfig| app["AppConfig"]
    app --> camera["Camera"]
    app --> detector["FaceDetector"]
    app --> tracker["FaceTracker"]
    app --> controller["Controller"]
    app --> arm["Arm<br/>(Pca9685, 2 Servo)"]
    app --> display["Display<br/>(WindowDisplay or MjpegDisplay)"]
```

| Library / folder                   | Content                                                                             |
|------------------------------------|-------------------------------------------------------------------------------------|
| `src/hardware/` (`bigbrother_hardware`) | `I2cDevice`, `Pca9685`, `Servo` and the servo calibration check                |
| `src/vision/` (`bigbrother_vision`)  | `Camera` (libcamera), `FaceDetector` (YuNet), `FaceTracker`                       |
| `src/control/` (`bigbrother_control`) | `Controller`: the control law, pure computation                                  |
| `src/display/` (`bigbrother_display`) | `Display` interface, `WindowDisplay`, `MjpegDisplay`, overlay drawing            |
| `src/config/` (`bigbrother_config`)   | `loadConfig`: TOML file → `AppConfig`                                            |
| `src/main.cpp`                     | the main loop, `Arm` (parks the arm), signal handling, command line                 |
| `tools/`                           | calibration and test programs                                                       |
| `model/`                           | YuNet model (ONNX)                                                                  |
| `3D_models/`                       | 3D-printed parts                                                                    |

Relationships:

- the configuration is read **once** in `main` and each module receives
  only its own structure: no global state, nothing initialized at load
  time;
- `Controller` knows nothing about the servos or the camera: it receives a
  face position and `dt`, and returns an angle step;
- `FaceDetector` has no memory; `FaceTracker` holds the memory of who is
  followed;
- the libraries only depend "downwards": `bigbrother_config` depends on the
  others, none of them depends on it. libcamera and toml++ are private
  dependencies, hidden in a single `.cpp` file each.

## Documentation

Learning notes explaining the concepts behind each part, with
diagrams and worked numbers, are in [`docs/`](./docs/):

| File                                          | Topic                                                         |
|-----------------------------------------------|---------------------------------------------------------------|
| [`i2c.md`](./docs/i2c.md)                     | The I2C bus: wiring, addresses, messages, Linux `/dev/i2c-1`  |
| [`pca9685.md`](./docs/pca9685.md)             | Servo PWM, the PCA9685's clock and registers, calibration     |
| [`camera.md`](./docs/camera.md)               | libcamera, threads, mutex, condition variable, `mmap`         |
| [`face_detection.md`](./docs/face_detection.md) | YuNet, scores, NMS, face selection                          |
| [`control.md`](./docs/control.md)             | Closed loop, P/I/D, `dt`, smoothing, dead zone, coasting      |
| [`main_loop.md`](./docs/main_loop.md)         | Signals, `steady_clock`, RAII parking, dry-run                |
| [`config.md`](./docs/config.md)               | TOML, toml++, every setting                                   |
| [`display.md`](./docs/display.md)             | X11 forwarding, polymorphism, HTTP, MJPEG, sockets            |

## Resources

- [libcamera documentation](https://libcamera.org/api-html/): camera
  manager, requests, controls
- [OpenCV `FaceDetectorYN`](https://docs.opencv.org/4.x/df/d20/classcv_1_1FaceDetectorYN.html)
  and the [YuNet model](https://github.com/opencv/opencv_zoo/tree/main/models/face_detection_yunet)
- [PCA9685 datasheet (NXP)](https://www.nxp.com/docs/en/data-sheet/PCA9685.pdf)
- [Linux I2C dev interface](https://www.kernel.org/doc/html/latest/i2c/dev-interface.html)
- [toml++ documentation](https://marzer.github.io/tomlplusplus/)
- [TOML specification](https://toml.io/en/)
- [man pages](https://man7.org/linux/man-pages/index.html): `socket`,
  `sigaction`, `mmap`, `poll`
- [cppreference](https://en.cppreference.com/): `std::jthread`,
  `std::condition_variable`, `std::optional`, `std::format`
- [CMake documentation](https://cmake.org/cmake/help/latest/)

>## Disclaimer
>1/ During this project, I used AI (Claude) as a mentor: it explained the
>concepts (I2C, PWM, control loops, threads, sockets...), proposed design
>options that I chose between, wrote code that I reviewed and tested on the
>real arm, and helped to write the documentation and this README.
>
>2/ This project is not intended to revolutionize the world of computer
>science. Above all, it is part of a process of learning and discovering
>new concepts, and allows me to keep a record of my progress.
>
>3/ If you find any errors, inconsistencies, or have any suggestions,
>please open an issue so we can discuss them :)
