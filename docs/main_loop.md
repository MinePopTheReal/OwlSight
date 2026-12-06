# The main loop (`src/main.cpp`)

This document explains how the `bigbrother` program puts the modules
together, measures time, stops cleanly on Ctrl+C, and always parks the arm.

---

## 0. Glossary

| Term | What it actually is |
|---|---|
| **Signal** | A notification sent by the Linux kernel to a process, which can arrive **at any moment**. Ctrl+C sends `SIGINT`, `kill` sends `SIGTERM`. |
| **Signal handler** | The function the kernel calls instead of the default behavior ("kill the process"). |
| **Async-signal-safe** | "Safe in a signal context": the few operations allowed inside a handler. |
| **Atomic** (`std::atomic`) | A variable that can be read and written from several contexts without the risk of a "half-written" read. |
| **`steady_clock`** | A stopwatch that only moves forward, steadily. Used to measure durations. |
| **Stack unwinding** | When an exception travels up, C++ destroys one by one the local objects of the functions it goes through (their destructors run). |
| **RAII guard** | An object whose only role is to perform an action in its destructor (here: parking the arm). |
| **Dry run** | Everything works, except the real action: the servos do not move. |

---

## 1. The journey of an image through the loop

```
 while (!gStopRequested) {
     waitForFrame (≤ 200 ms)         ── no image? loop again (and check the flag again)
          │
     now = steady_clock::now()       ── dt = now − previous image
          │
     detector.detect(frame)          ── every face                (~24 ms)
          │
     tracker.update(faces, now)      ── the face to follow, or nothing
          │
     controller.update(center, dt, current angles)  ── the (pan, tilt) step
          │
     arm.moveBy(step)                ── servos (or simulation in --dry-run)
          │
     status.maybePrint(...)          ── one line per second
          │
     display->show(...)              ── only with --display
 }
```

Construction order in `run()`: **software first, hardware last**. If the
camera or the model fails, the arm has not moved yet.

---

## 2. Stopping cleanly: signals

### The problem

By default, Ctrl+C **kills** the program on the spot: no destructor runs.
The arm stays frozen, servos powered, and the camera is not released
properly.

### The solution: a handler that raises a flag

```
 main loop                                   signal handler
 ─────────                                   ──────────────
 while (!gStopRequested) {         Ctrl+C ─▶  gStopRequested = true;   (and that's all)
     image, detection, servos...
 }
 → normal exit from the loop:
   the arm is parked, the destructors run
```

### Why the handler does **only** that

The signal interrupts the program **anywhere**: in the middle of a
`std::cout`, of a memory allocation, of an I2C write… If the handler did the
same thing again, it would run into half-finished work:

```
 main thread : writes byte 1 of the I2C message... ⚡ SIGNAL
 handler     : writes another I2C message          → the PCA9685 receives a mix
```

Hence the rule: in a handler, **only async-signal-safe operations**.
Writing to a lock-free `std::atomic<bool>` is one of them; printing,
allocating, taking a mutex or talking to I2C are not.

### Why `std::atomic<bool>` and not `bool`

- With a plain `bool`, the compiler can notice that the loop never modifies
  the variable, and read it **only once** before the loop: the Ctrl+C would
  never be seen.
- The signal can be received by **any thread**, including a libcamera
  thread. `std::atomic` guarantees that a write in one thread is correctly
  seen by a read in another one.
- `static_assert(std::atomic<bool>::is_always_lock_free)` checks **at compile
  time** that this atomic does not use a hidden lock (otherwise it would not
  be safe in a handler).

### `sigaction` and `extern "C"`

```cpp
struct sigaction action {};
action.sa_handler = onStopSignal;
::sigaction(SIGINT, &action, nullptr);
::sigaction(SIGTERM, &action, nullptr);
```

- `sigaction` is the POSIX function to install a handler. It is preferred
  over `std::signal`, whose behavior varies between systems.
- `extern "C"`: the kernel calls the handler like a C function. This keyword
  asks the compiler to make it callable "the C way".
- `SIGTERM` is handled too: it is sent by `kill` or when the Pi shuts down.

### The reaction time

`waitForFrame(frame, 200ms)` never blocks for more than 200 ms. The flag is
therefore checked at least 5 times per second: the program stops less than
0.2 s after Ctrl+C (plus 1 s to park the arm).

---

## 3. Measuring `dt`: `steady_clock`

| Clock | What it measures | Usable for `dt`? |
|---|---|---|
| `system_clock` | the "wall clock" time; can **jump** (NTP synchronization when the Pi boots, daylight saving time) | no: a jump backwards would give a negative `dt` |
| `steady_clock` | a stopwatch that only moves forward | **yes** |

```cpp
const auto now = Clock::now();
const double dtS = previous ? std::chrono::duration<double>(now - *previous).count() : 0.0;
previous = now;
```

- `previous` is a `std::optional<Clock::time_point>`: empty for the first
  image, which gets `dt = 0` (the controller does not move).
- `std::chrono::duration<double>(...)` converts the difference into
  **seconds**, with decimals (`.count()` gives the number).
- `now` is also used as the timestamp for `FaceTracker` (0.5 s forget
  delay).

---

## 4. Always parking the arm: the `Arm` class

There are three ways out of the loop:

```
 1. normal end
 2. Ctrl+C          → the loop ends normally thanks to the flag
 3. an exception    → I2C error, camera unplugged...
```

A `park()` written at the end of `run()` would miss case 3. An **RAII
guard** is used instead: `Arm` parks the arm **in its destructor**, and C++
guarantees that this destructor runs in all three cases. For case 3, it is
**stack unwinding**: the exception travels up from `run()` to `main()`'s
`catch`, and on the way all the local objects of `run()` are destroyed,
including `arm`.

```
 run()  { Camera camera; ... Arm arm; ... throw ... }
                                         │
              exception ─────────────────┘
              on the way up: ~Arm() (parks the arm), ~Controller(), ..., ~Camera()
                                         │
 main() { try { run(); } catch (...) { prints the error } }
```

Parking: center, wait 1 s, put the PCA9685 to sleep (servos released).

### Details

- **The destructor must never throw.** If it did during stack unwinding, the
  program would be stopped abruptly (`std::terminate`). Hence the
  `try/catch` in `~Arm()`, which only prints a warning.
- **`std::optional<Pca9685>` and `emplace()`**: in dry-run mode, **no**
  hardware is wanted. The objects are therefore "optional". As `Pca9685` and
  `Servo` can be neither copied nor moved, they are built **directly inside**
  the optional with `emplace(...)`.
- **Member order**: the servos keep a reference to the PCA9685, so it is
  declared first (built first, destroyed last).

---

## 5. Dry-run mode (`--dry-run`)

```bash
./build/bigbrother --dry-run
```

The whole chain runs (camera, detection, tracking, controller), but `Arm`
**does not touch the hardware**: it does not even open `/dev/i2c-1`. It
keeps **simulated** angles, applying the same limits as `Servo`.

It is the tool to check the signs **without risk**:

```
 face on the right of the image  → error x positive → pan must INCREASE
 face at the top of the image    → error y negative → tilt must INCREASE
```

Note: in dry-run mode, the camera does not really move. The error therefore
never decreases, and the simulated angles keep climbing up to the limit as
long as the face stays off-center. This is expected.

---

## 6. The status line

One line per second:

```
 31.9 fps | detect 24.3 ms | face error ( +11,  -2) px | pan   +4.2° tilt   -1.0° | tracking
```

| Field | Meaning |
|---|---|
| fps | images processed per second |
| detect | average detection time |
| face error | face center − image center, in pixels (`none` if no face) |
| pan / tilt | current angles of the servos (simulated in `--dry-run`) |
| mode | `tracking`: following a face · `coasting`: face just lost, keeps going · `holding`: face lost for less than 3 s, still · `returning`: going back to the center |

The mode comes from `Controller::mode()`, an `enum class` that says what the
controller did on the last image.

---

## 7. The configuration

All the settings (servo calibration, Kp, camera…) are read **once** at
startup from `config/bigbrother.toml` (see `docs/config.md`). `run()` loads
the file, prints any warnings, then hands each module **its own**
structure: `config.camera` to `Camera`, `config.controller` to
`Controller`, etc.

---

## 8. Usage

```bash
./build/bigbrother --dry-run   # 1. check the signs, servos still
./build/bigbrother             # 2. real tracking (servo power supply on)
./build/bigbrother --config other.toml   # another config file
./build/bigbrother --display window      # see the camera in a window (ssh -X)
./build/bigbrother --display web         # ... or in a browser (display.md §7)
./build/bigbrother --help
```

Ctrl+C to stop: "Stop requested.", then "Arm parked, servos released."
