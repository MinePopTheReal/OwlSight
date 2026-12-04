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
| `docs/` | Learning docs written for the user, in French (`i2c.md`, `pca9685.md`): concepts + diagrams + worked numbers. Keep them in sync with the code |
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
- **Graphical output**: **SSH X11 forwarding** (`ssh -X` + a window, e.g.
  `cv::imshow`), as a debug tool, optional at runtime. HTTP/MJPEG streaming
  is to be explained to the user as a possible later alternative; the
  display should sit behind an interface so it can be swapped.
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
  Currently hard-coded in `tools/servo_test.cpp`; to move to the TOML config.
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
- **Config format**: **TOML**, parsed with **toml++** (header-only,
  `libtomlplusplus-dev`). Chosen over JSON because it is meant to be edited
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
