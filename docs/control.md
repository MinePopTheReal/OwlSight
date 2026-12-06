# The controller: from a pixel error to servo motion

This document explains how the program decides **how much to turn the arm**
on each image (`src/control/controller.{hpp,cpp}`): the closed loop, P/I/D,
the role of `dt`, and the extras (smoothing, dead zone, speed limit, return
to the center).

---

## 0. Glossary

| Term | What it actually is |
|---|---|
| **Error** | The distance between where we are and where we want to be. Here: face center − image center. The controller's goal: bring it back to 0. |
| **Setpoint** | The target value. Here: error = 0 (face in the center). |
| **Closed loop** | The result of each action is measured again and influences the next action (the opposite: open loop, acting "blind"). |
| **Gain** (Kp) | The aggressiveness setting: how much to correct for a given error. |
| **Oscillation** | The arm overshoots the target, comes back, overshoots again… (≠ the PCA9685's oscillator, see `pca9685.md`). |
| **`dt`** | The time elapsed since the previous image, in seconds (~0.031 s at 32 fps). |
| **Field of view** (FOV) | The total angle the camera sees: ~53.5° wide, ~41.4° high for the OV5647. |
| **Delay** (latency) | The time between the moment the image is taken and the moment the servo has finished moving in response (~70 ms). |
| **Smoothing** (low-pass filter) | A running average that erases small, fast variations (the jitter of the box). |
| **Time constant** (τ, "tau") | A filter's reaction time: it catches up ~63 % of a change in τ seconds. |
| **Dead zone** | A range of errors too small to react to. |
| **Saturation** | Limiting a value to a maximum (max speed, max angle). |
| **Step** | The small rotation applied for **this** image: `moveBy(step)`. |

---

## 1. The problem: a closed loop

On each image, the error is measured:

```
 ┌───────────────────────────┐
 │             +      ●      │   + = image center (160, 120)
 │             ◄──────►      │   ● = face center  (200, 120)
 │             error = +40 px│
 └───────────────────────────┘
```

Since the camera is **on** the arm, every move changes the error of the
next image:

```
   ┌──▶ camera ──▶ detector ──▶ error ──▶ CONTROLLER ──▶ servos ──┐
   │                                                               │
   └──────────── the arm moves, the camera too, the error changes ◀┘
```

This is why the command is **incremental**: the controller does not compute
"the absolute angle to be at", but "how much further to turn", image after
image, until the error is zero.

---

## 2. From pixels to degrees

The servo speaks in degrees, the camera in pixels. The conversion factor
comes from the **field of view**:

```
         ╲      53.5°      ╱
          ╲               ╱        320 pixels share 53.5°:
           ╲             ╱         53.5 / 320 ≈ 0.167 °/px  (horizontal)
            ╲           ╱          41.4 / 240 ≈ 0.173 °/px  (vertical)
             ╲         ╱
              ╲  cam  ╱
```

Example: +40 px × 0.167 ≈ **+6.7°**. The pan would have to turn 6.7° to the
right to center the face.

**This conversion does not depend on the distance**: a face, near or far,
shifted by 40 px, is always 6.7° away from the camera's axis. This is why
the "gain that decreases when the face is large" of the old Python version
is not needed: it has no reason to exist once the reasoning is done in
degrees.

(It is a linear approximation: strictly speaking, the relation goes through
a tangent, but the error is small over 53°, and the closed loop corrects it
anyway.)

**The signs**: in an image, **x goes right** and **y goes down**. The
servos: positive pan = right, positive tilt = **up**. So:

```
 pan step  ∝ + error x      (face on the right → turn right)
 tilt step ∝ − error y      (face lower, y > 0 → negative tilt = go down)
```

---

## 3. P, I, D: three ways to react

A **PID** adds up three reactions to the error. Analogy: keeping a car in
the middle of its lane.

### P — Proportional: "the further I am, the harder I correct"

The steering wheel is turned in proportion to the error:

```
 rotation speed = Kp × error
```

```
 Kp too low              Kp well tuned           Kp too high
 (sluggish, slow)        (fast, no overshoot)    (oscillates)

 error                   error                   error
  │╲                      │╲                      │╲    ╱╲
  │ ╲                     │ ╲                     │ ╲  ╱  ╲  ╱‾╲
  │  ╲___                 │  ╲                    │──╲╱────╲╱───── 0
  │      ‾‾‾‾‾───── 0     │   ╲____________ 0     │
  └──────────── time      └──────────── time      └──────────── time
```

### I — Integral: "I've been off for a while, I correct more"

The error is **accumulated** over time. If a small error persists, the sum
grows and pushes harder and harder.

- Useful to follow someone **walking steadily**: P alone always stays a bit
  behind, I would catch up this lag.
- Risk: **windup**. If the servo is at its stop, the error cannot decrease,
  the sum grows forever, and when the person comes back, the arm overshoots
  the target by far.

### D — Derivative: "the error is shrinking fast, I brake before arriving"

It reacts to the **rate of change** of the error. It damps oscillations,
like a car's shock absorber.

- Risk: it amplifies **noise**. YuNet's box jitters by 1 to 2 px from one
  image to the next; D would see these small jumps as very fast changes and
  produce jerks.

### What this project uses: P only

Simple, predictable, and enough in practice. A D term would only be useful
in case of oscillations, and an I term only if following a moving person
remained too far behind (§10).

---

## 4. Why `dt` is essential

The old version applied a fixed correction **per image**:

```
 at 30 fps: 30 corrections per second
 at 60 fps: 60 corrections per second  → 2× more aggressive!
```

The behavior therefore changed with the light (32 fps in the dark, up to
~58 fps in full light). The arm could start oscillating just because a lamp
was switched on.

This version computes a **speed** (in °/s), then multiplies it by `dt`:

```
 step = Kp × error_in_degrees × dt
```

```
 30 fps:  ██ ██ ██ ██ ██ ██        medium steps, fewer of them
 60 fps:  █ █ █ █ █ █ █ █ █ █ █ █  steps 2× smaller, 2× more of them
          └────── 1 second ──────┘
          → same total motion per second
```

### A worked example

Kp = 3 /s, error = 6.7°, dt = 1/32 s:

```
 step = 3 × 6.7 × 0.031 ≈ 0.63°
```

On the next image, the error is a bit smaller, so the step too, and so on:
the arm **slows down as it gets closer**, without jerks.

### Understanding Kp = 3 /s

`1 / Kp` ≈ the time to catch up **63 %** of the remaining error:

```
 1/3 s  → 63 % caught up
 2/3 s  → 86 %
 1 s    → 95 %
```

### The limit: the delay

The image is always **~70 ms late** (capture + 24 ms of detection + servo
travel time). The arm therefore reacts to a situation that is already in the
past. If Kp is too large, it corrects "in the past", overshoots the target,
and oscillates. A common rule of thumb:

```
 Kp × delay < ~0.3   →   Kp < 0.3 / 0.07 ≈ 4 /s
```

This rule would give Kp ≈ 3 /s. **It turns out to be too cautious**: see
§10.

### The safeguard on `dt`

If an image arrives very late (a one-second "hiccup"), `dt` would be huge
and would give a single big jump. The controller therefore caps `dt` at
**0.1 s** (`kMaxDtS`): it acts as if only 0.1 s had passed.

---

## 5. The complete chain

With the code's default values:

```
 error (px)
   │  × degrees per pixel, sign flipped for tilt
   ▼
 error (°)
   │  smoothing (τ = 0.04 s)
   ▼
 smoothed error (°)
   │  soft dead zone (1°)
   ▼
 useful error (°)
   │  × Kp (6 /s)
   ▼
 speed (°/s)
   │  limit ±90 °/s
   ▼
 limited speed (°/s)
   │  × dt
   ▼
 step (°)  ──▶  Servo::moveBy(step)  (which still clamps to the mechanical limits)
```

Each axis (pan, tilt) goes through this chain independently.

### Smoothing (exponential low-pass filter)

On each image, the smoothed error goes **part of the way** towards the new
measurement:

```
 smoothed ← smoothed + α × (measurement − smoothed)     with   α = 1 − e^(−dt / τ)
```

- α between 0 and 1: the fraction of the way covered on this image;
- small `dt` (60 fps) → small α; large `dt` (30 fps) → larger α. The
  smoothing is therefore **the same per second**, whatever the number of
  images. It is the same idea as `step = speed × dt`, applied to the filter.
- τ = 0.04 s, at 32 fps: α ≈ 0.54. Each measurement only counts for about
  half, which erases the box's jitter.

```
 raw measurement:   ╱╲╱‾╲╱╲_╱‾╲╱‾╲      (the box jitters)
 smoothed error :   ‾‾‾‾‾‾‾‾‾‾‾‾‾‾‾      (calm curve)
```

The price: a bit **more delay**. Too large a τ → the arm reacts sluggishly
and late (risk of oscillation, see §4 and §10).

When the face is lost, the smoothing is **reset**: the first measurement
after it comes back is taken as is, instead of being mixed with an old value
that no longer makes sense.

### The soft dead zone

Without a dead zone, the arm "fidgets" endlessly around the center because
of the box's jitter. With a **hard** dead zone (cut off sharply), there is a
sudden jump when crossing the threshold. With a **soft** dead zone, the zone
is subtracted from the error:

```
 hard zone                          soft zone (the one used here)
 output                             output
   │      ╱                           │        ╱
   │     ╱                            │       ╱
   │    │  ← 1° jump                  │      ╱   ← starts from 0, no jump
 ──┼────┘────── error               ──┼─────╱────── error
   │   1°                             │   1°
```

**Expected consequence**: the arm stops as soon as the error drops below 1°
(~6 px). The face is therefore not perfectly centered, but **less than 1°**
from the center. That is the price of stability. The zone can be reduced if
it is a problem.

### The speed limit

If the face appears at the edge of the image (error ~27°), P would ask for
6 × 27 ≈ 160 °/s. The **90 °/s** limit prevents such sudden moves. The
**angle** limits (mechanical stops) are still handled by `Servo`.

---

## 6. When the face is lost

```
 face seen ── lost ─── 0.2 s ──────────────── 3 s ──────────────────────▶
              │          │                      │
              │ coasting │ still                │ gentle return to the center
              │ (§11)    │ (the person may have │ (20 °/s, down to 0°)
              │          │  just blinked or     │
              │          │  turned their head)  │
```

Two different delays, not to be confused:

| Delay | Who | Effect |
|---|---|---|
| 0.5 s | `FaceTracker` (`forgetAfter`) | forgets **which person** it was following |
| 3 s | `Controller` (`returnHomeAfterS`) | brings the **arm** back to the center |

To return to the center, the controller needs to know where the servos are:
this is why `update()` receives the current angles (`current`).

---

## 7. The code

### A "pure computation" controller

```cpp
PanTilt update(std::optional<cv::Point2f> faceCenter, double dtS, PanTilt current);
```

- **Input**: the center of the followed face (or nothing), `dt`, the
  current angles.
- **Output**: the step to apply on each axis, for example `{+0.63, -0.2}`.
- It **never touches the servos**: the main loop does
  `pan.moveBy(step.panDeg)`.

Benefits:
- testable without hardware (give it numbers, look at the numbers);
- makes a "dry-run" mode possible, which prints the commands without
  moving;
- the controller does not depend on `bigbrother_hardware`. It has its own
  CMake library, `bigbrother_control`, which only depends on OpenCV (for
  `cv::Point2f` and `cv::Size`).

### C++ details

- **`PanTilt`**: a small `struct` of two `double`s, used both for the
  current angles and for the steps. `return {};` returns a zero `PanTilt`
  ("don't move").
- **`std::optional<PanTilt> smoothedError_`**: empty = "no history" (first
  image, or face lost). It avoids a separate `bool` that could get out of
  sync.
- **The `axisStep` lambda**: the same sequence of operations (dead zone, Kp,
  limit, × dt) for both axes, written only once. `[&]` means it has access,
  by reference, to the surrounding variables (`config_`, `dtS`).
- **`std::clamp(v, min, max)`**: bounds a value; used for the speed limit
  and for the return to the center ("move towards 0, by at most
  `maxStep`").
- **`std::exp`**: the exponential, to compute α.
- The validation in the constructor refuses absurd settings (zero FOV,
  negative gain…) with `std::invalid_argument`, like the other modules.

---

## 8. Verification by simulation

A throwaway simulation (outside the repository) places a **still** face 10°
to the right and 5° up, and runs the controller at 30 then 60 fps (with
Kp = 3, τ = 0.1 s, dead zone 1.5°):

```
 fps 30: t=0.23 pan=5.04 | t=0.47 pan=7.46 | t=0.70 pan=8.28 | t=0.93 pan=8.48 | ... pan=8.51
 fps 60: t=0.25 pan=5.28 | t=0.50 pan=7.64 | t=0.75 pan=8.34 | t=1.00 pan=8.50 | ... pan=8.51
```

- **30 and 60 fps give the same trajectory**: that is the effect of `dt`.
- The arm stops at **8.5°** (not 10°): that is the 1.5° **dead zone**.
- Face lost: still for 3 s, then back to the center (8.5° at 20 °/s ≈
  0.4 s).

---

## 9. The settings (`ControllerConfig`)

| Setting | Value | Effect when increased |
|---|---|---|
| `horizontalFovDeg` / `verticalFovDeg` | 53.5 / 41.4 | converts more degrees per pixel (to be measured if tracking is imprecise) |
| `gainPerSecond` (Kp) | 6 /s | follows a moving target better, but overshoots more |
| `smoothingTimeS` (τ) | 0.04 s | calmer, but more delay, and larger overshoots |
| `deadZoneDeg` | 1° | more stable, but less precise centering |
| `maxSpeedDegPerS` | 90 °/s | allows more sudden moves |
| `returnHomeAfterS` | 3 s | waits longer before returning to the center |
| `returnHomeSpeedDegPerS` | 20 °/s | faster return to the center |

These are the code's default values. They are set in the `[controller]`
section of `config/bigbrother.toml` (see [config.md](config.md)).

---

## 10. Tuning Kp and the smoothing on the real arm

Values that are too cautious (for example Kp = 3, τ = 0.1 s, dead zone 1.5°)
give a "sluggish" arm that follows badly. A simulation **with delay** (the
image shows the arm's position from 2 images ago) explains why.

### P alone lags behind a moving target

For a face moving at constant speed, the arm ends up moving at the same
speed, but **with a constant lag**:

```
 lag ≈ face speed / Kp   (+ the dead zone)
```

It makes sense: to turn at 20 °/s, P needs an error of 20 / Kp degrees. No
error, no motion.

```
 face at 20 °/s:   Kp = 3, τ = 0.1  →  6.3° of lag (38 px)
                   Kp = 6, τ = 0.04 →  2.5° of lag (15 px)
                   Kp = 8, τ = 0.04 →  1.6° of lag (10 px)
```

This "arm that drags behind" is what feels sluggish.

### But too much Kp overshoots the target

A sudden 15° jump (a face appearing on the side):

```
 Kp = 3, τ = 0.1   →  overshoots by 0.7°
 Kp = 6, τ = 0.1   →  overshoots by 4.9°    ← smoothing makes everything worse
 Kp = 6, τ = 0.04  →  overshoots by 1.9°
 Kp = 8, τ = 0.04  →  overshoots by 3.6°
```

**Smoothing is itself a delay**: with τ = 0.1 s, it adds more than the
camera and the detection together. Reducing it to 0.04 s makes it possible
to raise Kp without overshooting too much.

### Why the "Kp × delay < 0.3" rule was too cautious

It aims for an arm that **never** overshoots. Accepting a small overshoot,
the real oscillation limit is much higher (several tens of /s for ~70 ms of
delay). The real trade-off is therefore:

```
 low Kp : drags behind a moving target
 high Kp: overshoots on sudden moves, then oscillates
```

### Chosen settings

**Kp = 6 /s, τ = 0.04 s, dead zone 1°** (the code's default values): about
2.5× less lag than with Kp = 3, for a moderate overshoot. The
`config/bigbrother.toml` file raises Kp further (8 to 10): the arm is more
responsive, at the cost of a slightly more visible overshoot. If the arm
still drags behind a walking person while a higher Kp makes it oscillate, it
is time to add an **I** term (§3), which is precisely meant to catch up this
constant lag.

---

## 11. Sudden moves: motion blur

Typical symptom: on a sudden move, the arm follows at first, loses the face
(although it stays in the frame), then finds it again when the person stops.
With more light, it follows almost all the time.

### The cause: motion blur

An image is not taken in an instant: the sensor gathers light during the
**exposure time**. In a dark room, the camera lengthens it (up to ~30 ms) to
get enough light. A face that moves during that time is **smeared**: YuNet
no longer recognizes it (score < 0.75).

The arm makes it worse: when it turns fast, **the whole image** moves during
the exposure. Hence a vicious circle:

```
 the person moves → the arm speeds up → blurred image → face lost → the arm stops dead
   → the person moves away from the center → ... → stops → sharp image → found again
```

### The fix: coasting (`coast_time_s`)

When the face is lost **while tracking**, the controller switches to
**`coasting`** mode: it keeps the last computed speed and decreases it
linearly down to 0 over `coast_time_s` (0.2 s by default), instead of
stopping dead.

```
 speed
   │ tracking    lost
   │ ──────────┐╲
   │           │  ╲   coasting: decreases down to 0
   │           │    ╲
   └───────────┴──────╲──────── holding ────── returning (after 3 s)
               0     0.2 s
```

The person usually keeps going in the same direction: the arm catches up,
the image becomes sharp again, and the face is found again **on the way**.

The complete timeline of a loss:

| Time since the loss | Mode | Arm |
|---|---|---|
| 0 → 0.2 s | `coasting` | keeps going, slowing down |
| 0.2 → 3 s | `holding` | still |
| > 3 s | `returning` | goes back to the center |

In the code, `trackStep()` remembers the commanded speed (`lastSpeed_`), and
`coastStep()` multiplies it by `1 − t / coast_time_s`. Once the coasting is
over, `lastSpeed_` is reset to zero so that it can never resume later.

Simulation (face at 40 °/s, 2 images out of 5 missed): lag after 1 s of
**4.0°** without coasting, **2.5°** with 0.2 s of coasting.

Risk: if the person **stops dead** right when the face is lost, the arm
overshoots them a bit for 0.2 s, then comes back. `coast_time_s = 0`
disables coasting.
