# The configuration (TOML)

All the program's settings are in **`config/bigbrother.toml`**. Edit it,
save it, restart: no need to recompile to change Kp or the calibration.

Code: `src/config/config.{hpp,cpp}`.

---

## 0. Glossary

| Term | What it actually is |
|---|---|
| **TOML** | *Tom's Obvious Minimal Language*: a text file format made to be written and read by humans. |
| **Key / value** | A line `gain = 8.0`: the key `gain` has the value `8.0`. |
| **Table** (section) | A group of keys, opened by `[name]`. Here: `[camera]`, `[controller]`… |
| **Nested table** | `[servos.pan]` = the table `pan` **inside** the table `servos`. |
| **Parser** | The code that reads the text and turns it into usable data. Here: the **toml++** library. |
| **Default value** | The value written in the code (in the `struct ...Config`), used when the key is missing from the file. |
| **Warning** | A message printed at startup, which does not prevent the program from running. |

---

## 1. TOML syntax in 2 minutes

```toml
# A comment: everything after # is ignored.

[controller]              # a table (section)
gain = 8.0                # a decimal number
threads = 4               # an integer
inverted = true           # a boolean: true or false (lowercase)
model = "model/x.onnx"    # a string: ALWAYS in quotes
pca9685_address = 0x40    # an integer written in hexadecimal

[servos.pan]              # table "pan" inside table "servos"
channel = 1
```

Common pitfalls:
- a string **without quotes** (`model = model/x.onnx`) is a syntax error;
- `True` or `TRUE` are not accepted, only `true`;
- the same key twice in the same table is an error.

### Why TOML rather than JSON

```
 JSON                                   TOML
 {                                      [controller]
   "controller": {                      gain = 8.0   # Kp, in 1/s
     "gain": 8.0                        dead_zone_deg = 1.0
     "dead_zone_deg": 1.0
   }                                    ← comments allowed, no quotes
 }                                        around the keys, no commas
 ← no comments allowed,                   and no braces
   a forgotten comma = error
```

---

## 2. The path of the settings

```
 config/bigbrother.toml
        │  toml++: text → tree of values
        ▼
 loadConfig()  ─── the ONLY code that knows TOML
        │  fills
        ▼
 AppConfig {                     ┌──▶ Camera(config.camera)
   hardware, pan, tilt,          ├──▶ FaceDetector(config.detector)
   camera, detector,      ───────┼──▶ FaceTracker(config.tracker)
   tracker, controller,          ├──▶ Controller(config.controller, ...)
   display                       ├──▶ Arm(config)  → Pca9685, Servo
 }                               └──▶ Display(config.display)
```

- The file is read **only once**, at startup. Changing it while the program
  runs has no effect: the program must be restarted.
- The modules (`Camera`, `Controller`…) know nothing about the file: they
  receive their `struct ...Config`, and do not know it comes from a file.
  TOML could be replaced by something else without touching them.
- toml++ is linked `PRIVATE` to the `bigbrother_config` library: only
  `config.cpp` includes it, like libcamera for `camera.cpp`.

---

## 3. The reading rules

| Situation | Example | What happens |
|---|---|---|
| Missing key | `smoothing_s` removed | the **code's default value** is used |
| Missing servo calibration | no `[servos.tilt]` | **error**: no default value is safe |
| Unknown key | `gian = 8.0` (typo) | **warning** with the line number, the key is ignored |
| Wrong type | `gain = "fast"` | **error** with the line number |
| Non-integer where an integer is needed | `channel = 1.5` | **error** |
| Absurd value | `channel = 300`, `center_pulse_us = 2400` | **error**, even in `--dry-run` |
| Syntax error | forgotten quote | **error** with line and column |
| File not found | | **error** |

Real examples of messages:

```
Warning: config/bigbrother.toml:53: unknown key 'controller.gian' (ignored; typo?)
Error: config/bigbrother.toml:53: 'controller.gain' must be a number
Error: config/bigbrother.toml:42:9: Error while parsing value: could not determine value type
Error: config/bigbrother.toml: [servos.tilt]: servo: angle -53.4 deg gives a 2993 us pulse, outside the safe 500-2500 us range
```

**Why a warning, and not nothing at all, for an unknown key?** Without a
message, `gian = 12.0` would be silently ignored: the program would run with
Kp's default value, and you could search for a long time why the setting
"does not work". The warning gives the exact line.

**Why is an integer accepted for a decimal?** `gain = 8` and `gain = 8.0`
give the same thing: toml++ converts when there is **no loss**. The
opposite (`channel = 1.5` → 1?) would lose information: it is refused.

---

## 4. The code

### `SectionReader`: reading a table while noting what was read

```cpp
SectionReader& s = section(subTable(root, "controller", ...), "controller");
s.read("gain", c.gainPerSecond);        // optional: keeps the default value if missing
s.require("channel", servo.channel);    // required: error if missing
```

- `read` and `require` are **templates**: the code is written once for every
  type (`double`, `int`, `bool`, `std::string`…). The compiler generates one
  version per type used.
- `if constexpr` picks **at compile time** the right conversion for the
  requested type. For a `bool` or a string, `value_exact` is used (no
  conversion: otherwise toml++ would accept `1` as `true`).
- Each `read` or `require` marks the key as "known". At the end,
  `collectUnknownKeys` goes through the table and reports every key that was
  never asked for: those are the typos.

### Why a `std::deque` and not a `std::vector`

All the `SectionReader`s are kept in a list, to check for unknown keys at
the end. And **references** to its elements are kept
(`SectionReader& s = ...`).

```
 std::vector: a single block of memory
 [A][B][C]  + adding D, no room left → new block, everything is MOVED
 [A][B][C][D]   (elsewhere)      → a reference to the old A points to nothing

 std::deque: several blocks
 [A][B][C] [D]  → A, B, C never move when adding at the end
```

A reference that points to freed memory (a *dangling reference*) is one of
the sneakiest bugs in C++: the program can work by chance, then crash later
somewhere else.

### A shared check: `validateServoConfig`

The calibration check (channel 0–15, pulses within 500–2500 µs, travel that
contains 0°) used to be in the `Servo` constructor. But in `--dry-run`, no
`Servo` is created: a wrong calibration would only have been discovered on
the first real run. It was therefore moved into a function, called **both**
by `Servo` and by `loadConfig`.

---

## 5. Every setting

### `[hardware]`

| Key | Default | Role |
|---|---|---|
| `i2c_bus` | `"/dev/i2c-1"` | the I2C bus (see `i2c.md`) |
| `pca9685_address` | `0x40` | the PCA9685's address (`i2cdetect -y 1`) |

### `[servos.pan]` and `[servos.tilt]` (required)

| Key | Role |
|---|---|
| `channel` | PCA9685 channel (0–15) |
| `center_pulse_us` | pulse that points the camera straight ahead |
| `inverted` | `true` if a longer pulse turns left / down |
| `min_angle_deg`, `max_angle_deg` | travel limits (silent clamping) |
| `us_per_degree` | optional, default 2000/180 ≈ 11.1 |

These values come from `./build/servo_calibrate <channel>`, which directly
prints the TOML block to paste (see `pca9685.md` §11).

### `[camera]`, `[detector]`, `[tracker]`

| Key | Default | Role |
|---|---|---|
| `camera.width`, `camera.height` | 320, 240 | image size (and detector input) |
| `camera.min_fps`, `camera.max_fps` | 30, 60 | frame rate range (`camera.md` §9) |
| `detector.model` | `"model/face_detection_yunet_2023mar.onnx"` | path relative to the folder the program is run from |
| `detector.score_threshold` | 0.75 | minimum confidence (`face_detection.md` §3) |
| `detector.nms_threshold` | 0.3 | overlap of duplicates |
| `detector.threads` | 4 | cores used |
| `tracker.forget_after_ms` | 500 | loss duration before choosing another face |

### `[display]` (only with `--display`, see `display.md`)

| Key | Default | Role |
|---|---|---|
| `max_fps` | 0 | maximum images shown per second (0 = all) |
| `scale` | 1.0 | enlargement of the image sent |
| `web_port` | 8080 | port of the web stream |
| `web_allow_network` | false | `true` = visible to the whole local network, without a password |
| `jpeg_quality` | 80 | JPEG quality of the web stream (1–100) |

### `[controller]` (tracking tuning, see `control.md`)

| Key | Default | When increased |
|---|---|---|
| `gain` (Kp) | 6 | follows faster, but overshoots the target more |
| `smoothing_s` | 0.04 | calmer, but more delay |
| `dead_zone_deg` | 1.0 | more stable, less precise centering |
| `max_speed_deg_per_s` | 90 | allows sudden moves |
| `coast_time_s` | 0.2 | keeps going longer when the face is lost (blur); 0 = stops at once |
| `return_home_after_s` | 3 | waits longer before returning to the center |
| `return_home_speed_deg_per_s` | 20 | returns faster |
| `horizontal_fov_deg`, `vertical_fov_deg` | 53.5 / 41.4 | converts more degrees per pixel |

---

## 6. Tuning the tracking: recommended method

Change **one setting at a time**, then restart:

```
 1. gain: raise it in steps of 2 (8 → 10 → 12...) until the arm visibly
    OVERSHOOTS the target on a sudden move, then go back down one step.
 2. If the arm shakes around the center: a slightly larger dead_zone_deg,
    or a slightly larger smoothing_s (0.06).
 3. If the arm drags behind a walking person while a higher gain makes it
    oscillate: that is the limit of P alone → I term (control.md §3).
```

```bash
nano config/bigbrother.toml      # or another editor
./build/bigbrother               # restart
./build/bigbrother --dry-run     # check a file without moving the arm
```
