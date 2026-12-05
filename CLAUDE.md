# BigBrother — Face-tracking robot arm

## Context

A small robot arm fitted with a camera, whose goal is to track a **real
human face** (actual face detection, not just a color or shape threshold).
The arm already exists and works. The previous version of the project was
written in Python before the user gained their current level of knowledge:
it is neither clean, nor optimized, nor idiomatic. The goal is to **rewrite
everything in C++**, this time applying good architecture and coding
practices.

## Repository layout

| Path | Content |
|---|---|
| `3D_models/` | STL/STEP files of the 3D-printed frame (designed by the user) — keep |
| `model/` | YuNet face-detection model (`face_detection_yunet_2023mar.onnx`, fp32) — keep |
| `legacy_python/` | **Previous Python version** (src, config.ini, Makefile, uv files, venv). Git-ignored, kept only as a reference during the rewrite, **to be deleted** once the C++ version reaches parity |
| `docs/` | Learning docs written for the user, in French (`i2c.md`, `pca9685.md`, `camera.md`,
`face_detection.md`, `control.md`, `main_loop.md`, `config.md`, `display.md`): concepts + diagrams + worked numbers. Keep them in sync with the code |
| `README.md` | README skeleton (still describes the Python project; to rewrite later) |

The legacy code is a **reference for behavior, not for style**: read it to
avoid losing what worked, never copy its structure.

### Behaviors from the legacy version worth preserving

- Face detection with **YuNet** (`cv::FaceDetectorYN`): input 320×240,
  `score_threshold=0.75`, `nms_threshold=0.3`, `top_k=1`.
- Camera at 320×240, requested at 60 FPS.
- Servo channels (confirmed 2026-12-04): **channel 1 = pan** (lateral),
  **channel 0 = tilt** (vertical). Legacy home angles 97°/80° are superseded
  by the centered convention below.
- Observed on 2026-12-04 (raw 0–180° servo angles, 750–2250 µs): pan 180° =
  left, tilt 180° = down. The legacy "inverted X axis" came from this mounting.
- Control is **incremental**: the camera moves with the arm, so the pixel
  error (face center − image center) is converted to a *relative* angle
  correction added to the current angle.
- Gain decreases when the face is large (close): legacy used
  `gain = (frame_area − face_area) / 1e6` (≈0.07 °/px), with integer
  rounding acting as an implicit ~7 px dead zone.

### Known flaws of the legacy version (do not reproduce)

- Correction applied once per frame, independent of elapsed time → behavior
  depends on FPS (risk of oscillation). The new controller must use `dt`.
- Out-of-range rotation errors were silently ignored (exception built but
  never raised).
- Side effects at import (hardware initialized globally), config reloaded by
  every component, image center hard-coded.
- `imshow` required an X server (hence the VNC habit).

## Hardware

| Component | Details |
|---|---|
| Computer | Raspberry Pi 4 |
| Camera | mounted at the end of the arm, CSI-compatible module (not an official Pi Camera, but equivalent); works with `rpicam-*` tools |
| Motor driver | PCA9685 (or a clone) — confirmed via `i2cdetect -y 1`: addresses 0x40 (base) and 0x70 (All Call) detected |
| Servo 1 | Miuzei, 180° travel (500–2500 µs), **lateral** axis (pan), PCA9685 channel 1 |
| Servo 2 | Miuzei, 180° travel (500–2500 µs), **vertical** axis (tilt), PCA9685 channel 0 |
| Frame | 3D-printed parts, designed by the user |
| Servo power | **dedicated power supply**, separate from the Pi's 5V rail (the servos draw too much current for the Pi's rail) — grounds (GND) tied together between the servo supply and the Pi |

**Important**: the terminal is an SSH connection with no X server on the Pi
— never assume a window can be opened unless the program was launched via
`ssh -X` (see "Graphical output" below). The display must always be
**optional**: the program must run fully headless.

## Development environment (state on 2026-12-03)

- g++ 14.2, CMake, OpenCV, libcamera and toml++ dev packages installed (see
  "Packages" below). `i2c-tools` available (`i2cdetect`, `i2cset`).

## Collaboration mode (AI behavior rules)

This project follows a **strict active-mentoring mode**, stricter than the
user's general default preferences:

1. **Assume the user knows nothing**, even though the project has already
   been built once in its previous version. Before writing code involving a
   given concept (I2C, PWM, control loops, image processing, concurrency,
   C++ memory management, etc.), **explain the concept** before or alongside
   the code that uses it. Don't assume prior knowledge.
2. **Ask as many questions as needed before each step.** Before writing a
   piece of code or making an architecture decision, present the options,
   their trade-offs, and ask for confirmation. Don't chain steps together
   without explicit agreement.
3. **The architecture belongs to the user.** The AI proposes, advises, flags
   bad practices or risky choices, and can push back on a decision — but the
   final call is the user's. Challenging a choice is not the same as
   refusing to implement it once it's settled.
4. **Explain the code produced, after (or while) writing it**: what each
   part does, why this choice over another, what pitfalls it avoids.
5. **No git commits by the AI, ever.** All commits are made exclusively by
   the user. The AI may suggest a commit message if asked, but must never
   run `git commit`.
6. **Quality goal**: clear, optimized, and working code — in that order of
   priority (it must work first, then be clean, then be optimized where it
   matters).

## Decisions made

- **Language**: C++
- **Tracking target**: a real face (actual face detection, not simple color
  thresholding)
- **Face detection**: **YuNet** via OpenCV's `cv::FaceDetectorYN`, **fp32**
  model `model/face_detection_yunet_2023mar.onnx` (from opencv_zoo). Chosen
  over Haar cascades for accuracy (profiles, lighting, confidence score)
  while staying real-time on the Pi 4 CPU. The legacy `int8bq`
  (block-quantized) model does not load with Debian's OpenCV 4.10 (moved to
  `legacy_python/model/`). Measured on the Pi at 320×240, 4 threads: fp32
  and plain int8 are both ~24 ms/frame (~41 fps), so fp32 was chosen (same
  speed, no quantization loss).
- **Camera capture**: **libcamera** used directly from C++ (lowest overhead:
  no GStreamer pipeline, no extra process, direct buffer access). The
  user's priority is low resource usage.
  Implemented in `src/vision/camera.{hpp,cpp}` (library `bigbrother_vision`,
  libcamera linked PRIVATE via pkg-config, header only forward-declares
  libcamera types). Sensor: **OV5647** (640x480 mode, max 58.9 fps).
  Format `formats::RGB888` (= BGR bytes in memory, OpenCV order, no CPU
  conversion), 4 buffers, mmap'd once. **Copy strategy (A)**: the callback
  (libcamera thread) clones the frame, swaps it into a mutex-protected
  "latest frame" mailbox, rings a condition variable and requeues the request
  at once; `waitForFrame(cv::Mat&, timeout)` shares the image (refcount, no
  second copy). **Frame rate range 30–60 fps** via `FrameDurationLimits`.
  Test tool `tools/camera_test`. Verified 2026-12-04: 31.9 fps in a dark room,
  colors identical to `rpicam-still`.
  Stop race fixed: a `requeue_` flag under the mutex stops the callback from
  requeuing once `cleanup()` begins (mutex released before `stop()` to avoid
  a deadlock).
- **Face detection module** (`src/vision/face_detector.{hpp,cpp}`):
  `FaceDetector::detect()` returns **all** faces (`std::vector<Face>`, best
  score first), stateless. `Face` = box clamped to the image, center from the
  **unclamped** box, score, 5 landmarks. Config: model path, score 0.75,
  NMS 0.3, 4 threads (global `cv::setNumThreads`). Measured: ~24 ms/frame.
- **Face selection** (`src/vision/face_tracker.{hpp,cpp}`, user's choice):
  `FaceTracker::update(faces, now)`: no lock → largest face; locked → face
  nearest to the previous center. Lock kept through losses shorter than
  `forgetAfter` (500 ms, time-based, not frame-based). Test tool
  `tools/face_test` (camera → detector → tracker, saves an annotated image).
- **Controller** (`src/control/controller.{hpp,cpp}`, library
  `bigbrother_control`, OpenCV core only): **pure computation**, never
  touches the servos. `update(optional faceCenter, dt, current PanTilt)` →
  `PanTilt` step for `moveBy`. Chain: px → deg via FOV (datasheet 53.5°×41.4°,
  measure later only if imprecise) → exponential smoothing (τ 0.04 s,
  α = 1−e^(−dt/τ), reset on loss) → soft dead zone 1° → Kp 6 /s → speed
  limit 90 °/s → × dt (dt capped at 0.1 s). Tilt sign inverted (image y
  down). Legacy "gain decreases with face size" **dropped** (angle conversion
  is distance-independent). Face lost: hold, then return to center at
  20 °/s after 3 s. Simulated: identical trajectory at 30 and 60 fps.
  **No unit tests for now** (user's choice).
  First real run (Kp 3, τ 0.1, dz 1.5) was "much too sluggish": a P
  controller lags a moving face by ≈ speed/Kp, and τ 0.1 added more delay
  than camera+detection. Retuned to Kp 6, τ 0.04, dz 1.0 (simulated with a
  2-frame delay: lag 2.5° at 20 °/s, 1.9° overshoot on a 15° step).
- **Main loop** (`src/main.cpp`, program `bigbrother`): the real app (user's
  choice, no separate track_test). Builds software first (camera, detector,
  tracker, controller), hardware last (`Arm`). `dt` from `steady_clock` at
  frame receipt (option A; libcamera SensorTimestamp only if irregularities
  are seen). Stop: `sigaction` on SIGINT/SIGTERM sets a lock-free
  `std::atomic<bool>`; the loop checks it (waitForFrame timeout 200 ms).
  `Arm` (in main.cpp) = RAII guard owning `optional<Pca9685>`/`optional<Servo>`,
  parks in its destructor (normal exit, Ctrl+C, exceptions). `--dry-run`:
  no hardware opened, angles simulated with the same clamping. Status line
  once per second (fps, detect ms, face error px, angles,
  tracking/holding/returning via `Controller::mode()`). Minimal hand-written
  argv parsing: `--config <file>`, `--dry-run`, `--help`.
- **Config** (`src/config/config.{hpp,cpp}`, library `bigbrother_config`,
  toml++ linked PRIVATE — Debian ships toml++ as a compiled shared lib, found
  with `find_package(tomlplusplus)`): the **only** module that knows TOML.
  `loadConfig(path)` → `LoadedConfig{AppConfig, warnings}`; `AppConfig`
  groups the modules' existing structs (+ `HardwareConfig`: i2c bus,
  PCA9685 address). File `config/bigbrother.toml` (versioned, commented),
  default path, `--config` to override; no per-value CLI overrides. Rules
  (user's choices): missing key → code default, **except `[servos.pan]` /
  `[servos.tilt]` (required)**; unknown key/section → **warning** with line
  number (not an error); wrong type / bad value / syntax → error with
  file:line. Bools and strings read with `value_exact` (no conversion).
  Servo calibration validated at load time via `validateServoConfig()`
  (shared with the `Servo` constructor) so `--dry-run` catches bad values.
  `servo_test [config]` reads the config; `servo_calibrate` prints a TOML
  block to paste. Shipped with gain = 8 (6 was still "too sluggish").
- **Graphical output**: **SSH X11 forwarding** (`ssh -X` + a window, e.g.
  `cv::imshow`), as a debug tool, optional at runtime. HTTP/MJPEG streaming
  explained to the user (docs/display.md §7) as a possible later
  alternative. Implemented in `src/display/` (library `bigbrother_display`):
  abstract `Display` (virtual `show`, `quitRequested`) → `WindowDisplay`
  (imshow + waitKey(1); q/Esc/closing the window = quit; refuses to start
  with a clear message if `$DISPLAY` is empty). Overlay drawing separate
  (`drawOverlay`, reused by face_test): tracked face green, others gray,
  landmarks, score, center cross, dead-zone rectangle
  (`Controller::deadZonePixels()`), center→face line, status text. Drawn on
  a copy (`frame` shares the camera mailbox memory). User's choices:
  enabled by CLI `--display` (off by default, headless stays the default);
  `[display] max_fps` (default 0 = every image, "as smooth as possible but
  adjustable") and `scale` (default 1 = 320×240). Display stays in the
  single loop; the status line reports display ms to decide if a thread is
  ever needed. Not yet tested with a real `ssh -X` session (no Xvfb on the
  Pi); overlay drawing verified on a saved image.
- **Motor driver**: PCA9685 (or clone), I2C communication — confirmed
- **PCA9685 driver**: **hand-written** over `/dev/i2c-1` (Linux i2c-dev,
  `ioctl`), no external library — a learning goal of the user.
  Layers: `I2cDevice` (RAII on the fd) → `Pca9685` (registers, µs) →
  `Servo` (degrees) in `src/hardware/`; manual tools `tools/servo_test`,
  `tools/servo_calibrate`.
- **Error handling**: exceptions (`std::system_error` for system calls,
  `std::invalid_argument` / `std::out_of_range` for bad parameters).
- **Servo limits**: out-of-range angles are **clamped** silently (no error):
  never command a servo beyond its allowed travel.
- **Servo angle convention**: **logical angles centered on 0** (0° =
  camera straight ahead = rest position; positive = right for pan, up for
  tilt; nominal travel −90..+90). `ServoConfig` holds the calibration:
  `centerPulseUs`, `usPerDegree` (default 2000/180: the Miuzei servos
  cover 180° over 500–2500 µs), `inverted`, `minAngleDeg`/`maxAngleDeg`. Any
  pulse outside 500–2500 µs is refused. Calibration values come from
  `tools/servo_calibrate <channel>` (arrow keys, marks c/n/p, 2° safety margin
  on limits). Measured 2026-12-04 (frame never reached, limits = servo range):
  - pan  (ch 1): center 1500 µs, inverted, −88..+88°
  - tilt (ch 0): center 1885 µs, inverted, −53.4..+122.7° (horn mounted
    off-center)
  Stored in `config/bigbrother.toml` (`[servos.pan]`, `[servos.tilt]`).
- **Shutdown**: "park" = go to center, wait, then put the PCA9685 to sleep
  (servos released). The `Pca9685` destructor only puts it to sleep, as a
  safety net if the program crashes.
- **Build system**: **CMake** (user wants to learn it; little practice so
  far — explain each CMake concept as it is introduced).
- **Threading**: **single loop for now** (grab latest frame → detect →
  control → optional display). libcamera's completion callback only stores
  the latest frame in a "mailbox". Move to a multi-threaded pipeline only if
  measurements show it is needed.
- **Control law**: time-aware controller using `dt`, starting as **P**
  with dead zone, smoothing of the face position and output clamping; add a
  D term only if oscillation is observed. Explain P/I/D before coding it.
- **Config format**: **TOML**, parsed with **toml++**
  (`libtomlplusplus-dev`, compiled shared library on Debian). Chosen over JSON because it is meant to be edited
  by humans (comments allowed, readable, typed values).
- **User's workstation**: Omarchy (Arch Linux + Hyprland, i.e. Wayland). The
  X11-forwarded window is displayed through XWayland.

## Module breakdown (agreed outline, details to refine)

`Camera` (libcamera) → `FaceDetector` (YuNet) → `Controller` (control law)
→ `ServoDriver` (PCA9685 over I2C); optional `Display` behind an interface
(X11 window now, MJPEG possible later); `Config` + CLI read once at startup
and passed to the modules (no global state, no hardware init at load time).

## Packages (Debian on the Pi, checked 2026-12-03)

Installed: `cmake` 3.31, `libopencv-dev` 4.10, `libcamera-dev` 0.8,
`libtomlplusplus-dev` 3.4. Also OK: `xauth` installed,
`X11Forwarding yes` in sshd_config.

Build: `cmake -S . -B build && cmake --build build`, run from the repo root
(`./build/bigbrother`; the model path is relative to the repo root).

## Open questions

- Exact interfaces of each module (to define step by step with the user).
