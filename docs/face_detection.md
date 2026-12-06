# Face detection and tracking (YuNet)

This document explains how the program finds the faces in an image
(`src/vision/face_detector.{hpp,cpp}`), then how it picks the one to follow
(`src/vision/face_tracker.{hpp,cpp}`).

---

## 0. Glossary

| Term | What it actually is |
|---|---|
| **Neural network** | A huge mathematical formula: millions of multiply-adds whose coefficients (the **weights**) were tuned automatically by showing it thousands of annotated images. It does not "understand" anything: it computes. |
| **CNN** (convolutional network) | A network specialized in images: it slides small filters over the image (edges, corners, then eyes, noses, then whole faces). |
| **Model** | The file that holds the network and its weights: `model/face_detection_yunet_2023mar.onnx` (232 KB). |
| **ONNX** | A standard file format for models. OpenCV can read it. |
| **Inference** | One pass of an image through the network, to get a result. Here: ~24 ms. |
| **fp32 / int8** | The precision of the model's numbers: 32-bit floats, or 8-bit integers (smaller, sometimes faster). On the Pi, same speed, so fp32 is kept. |
| **Candidate** | A face "proposal" made by the network, before filtering. |
| **Score** (confidence) | Between 0 and 1: how strongly the network thinks the candidate is a face. |
| **Bounding box** | The rectangle around the face: `x, y` (top-left corner), `width, height`. |
| **Landmarks** | 5 points: right eye, left eye, nose, right and left corners of the mouth. |
| **IoU** | *Intersection over Union*: how much two boxes overlap (0 = not at all, 1 = identical). |
| **NMS** | *Non-Maximum Suppression*: the filtering step that removes duplicates (see §3). |
| **Detection** | Finding the faces in **one** image. No memory. |
| **Tracking** | Linking detections from one image to the next to stay on the **same** person. |

---

## 1. The journey of an image

```
 Camera ──BGR 320×240──▶ FaceDetector ──every face──▶ FaceTracker ──the face to follow──▶ (Controller)
                          (YuNet, no memory)           (with memory)
```

Two classes, two responsibilities:
- **`FaceDetector`** answers "where are the faces in this image?". Same
  image, same answer.
- **`FaceTracker`** answers "which one is **our** person?". It remembers the
  previous image.

---

## 2. What YuNet returns

For each face, OpenCV returns a row of **15 numbers** (`float`s):

```
 column  :  0   1   2   3 │ 4   5 │ 6   7 │ 8   9 │ 10  11 │ 12  13 │ 14
            x   y   w   h │ R eye │ L eye │ nose  │ mouth  │ mouth  │ score
            └── box ────┘ │   (x,y) of each landmark                 │
```

All the rows form a `cv::Mat` matrix of N rows × 15 columns. With 2 faces:

```
 ┌──────────────────────────────────────────────────────────────┐
 │ 118  64  71  92 │ 140 101 │ 173 100 │ 157 120 │ ... │ 0.92   │  ← face 1
 │  12  80  40  51 │  22 101 │  38 100 │  30 112 │ ... │ 0.81   │  ← face 2
 └──────────────────────────────────────────────────────────────┘
```

`parseRow()` turns each row into a readable `Face`: `face.box`,
`face.center`, `face.score`, `face.landmarks[Face::Nose]`, etc.

### The box that overflows

If a face is cut by the border, YuNet can return `x = -12`:

```
      image (320 px wide)
  ┌──────────────────────────┐
┌─┼──────┐                   │
│ │ box  │  ← x = -12: the box goes outside the image
│ │  ×   │     × = center of the RAW box (still inside the image)
└─┼──────┘                   │
  └──────────────────────────┘
```

- **`box`** is **clamped** to the image, with `rawBox & imageArea`: in
  OpenCV, `&` between two rectangles gives their **intersection** (the
  common part). It is used for drawing and comparing sizes.
- **`center`** is computed from the **raw** box. It is the best estimate of
  the real center of the face: the center of the clamped box would be
  shifted towards the inside of the image, and the arm would turn less than
  needed.

---

## 3. The two filters: score threshold and NMS

Before the output, the network produces **hundreds of candidates**. Two
filters sort them.

### Filter 1: the score threshold (0.75)

```
 candidate A: score 0.93  ✔ kept
 candidate B: score 0.88  ✔ kept
 candidate C: score 0.41  ✘ dropped (a curtain that vaguely looks like a face)
```

The higher the threshold, the fewer false detections, but the higher the
risk of missing a real face (in profile, badly lit).

### Filter 2: NMS (*Non-Maximum Suppression*)

**The problem**: the network looks at the image in small overlapping
pieces. The same face is therefore seen **several times**, with almost
identical boxes:

```
 before NMS                        after NMS
 ┌───────────────┐                 ┌───────────────┐
 │ ┌┄┄┄┄┄┄┄┐     │                 │ ┌───────┐     │
 │ ┊┌───────┐    │                 │ │       │     │
 │ ┊│ ┌┄┄┄┄┄┼┐   │                 │ │ 0.93  │     │
 │ └┼┄┼┄┄┄┄┄┘┊   │      ──▶        │ └───────┘     │
 │  │ ┊ 0.93 │┊   │                 │               │
 │  └─┼──────┘┊   │                 │               │
 │    └┄┄┄┄┄┄┄┘   │                 │               │
 └───────────────┘                 └───────────────┘
 3 boxes: 0.93, 0.90, 0.86         a single box: the best one
 on the SAME face
```

Without NMS, it would look like 3 people.

**Measuring the overlap: IoU.**

```
  ┌────────┐
  │   A  ┌─┼──────┐        IoU = area of the common part
  │      │▓│      │              ─────────────────────────────
  └──────┼─┘  B   │              total area covered by A and B
         └────────┘
```

- two identical boxes: IoU = 1;
- two boxes that do not touch: IoU = 0.

**The algorithm**, in words:
1. sort the candidates from best to worst score;
2. take the best one: it is **kept**;
3. remove every candidate that overlaps it with an IoU > **0.3** (they are
   duplicates of the same face);
4. start again with the best remaining one, until none are left.

"Non-Maximum Suppression" literally means "remove what is not the maximum":
in each group of overlapping boxes, only the best score survives.

Two **different people**, side by side, have boxes that barely overlap
(IoU < 0.3): both are kept.

---

## 4. Choosing the face to follow (`FaceTracker`)

The rule:

```
 no face followed yet?     ──▶  take the LARGEST one (the closest person)
 already following a face? ──▶  take the one NEAREST to its previous position
```

Example, with two people and the previously followed face at `+`:

```
 ┌──────────────────────────────┐
 │                              │
 │   ┌────┐  +          ┌──────┐│
 │   │ P1 │             │  P2  ││   P2 is larger, but P1 is closer
 │   └────┘             │      ││   to "+": the tracker stays on P1.
 │                      └──────┘│   The arm does not jump from one person to another.
 └──────────────────────────────┘
```

### A momentary loss

If **no** face is seen (a blink, a turned head, blur), the tracking is not
forgotten at once: it is kept for **`forgetAfter` = 500 ms**. After that
delay, it starts from scratch (the largest face). The delay is counted in
**time**, not in number of images, so that the behavior does not depend on
the fps: this was a flaw of the old version.

### C++ details

- `std::optional<Face>`: "a `Face`, or nothing". `update()` returns
  `std::nullopt` when there is no face. It is tested with `if (tracked)`,
  and read with `*tracked` or `tracked->center`.
- `std::ranges::min_element(faces, {}, projection)`: returns the element for
  which the **projection** (a lambda that computes one value per face) is
  the smallest. Here, the projection is the distance to the previous
  position. The `{}` in the middle means "compare with the normal `<`".
- **The squared distance**: `dx² + dy²` is compared without taking the
  square root. If `a² < b²`, then `a < b` (for positive distances). It saves
  a useless computation.

---

## 5. The settings (`FaceDetectorConfig`, `FaceTrackerConfig`)

| Setting | Value | Effect |
|---|---|---|
| `modelPath` | `model/face_detection_yunet_2023mar.onnx` | relative: run from the repository root |
| `scoreThreshold` | 0.75 | minimum confidence |
| `nmsThreshold` | 0.3 | IoU above which two boxes are duplicates |
| `threads` | 4 | Pi cores used by the network (a **global** OpenCV setting) |
| `forgetAfter` | 500 ms | loss duration before forgetting the followed person |

These are the code's default values. They are set in the `[detector]` and
`[tracker]` sections of `config/bigbrother.toml` (see [config.md](config.md)).

The network's input size adapts by itself to the image it receives:
`setInputSize()` is only called when the size **changes**, because it is a
costly operation.

---

## 6. Testing

```bash
./build/face_test            # 10 s, annotated image in build/face_test.jpg
./build/face_test 20 me.jpg  # 20 s, another file
```

One line per second:

```
 31.9 fps | detect 24.2 ms | 1 face(s) | tracked center (171,118) error ( +11,  -2) score 0.91
```

- **error** is the difference between the center of the face and the center
  of the image (in pixels), i.e. exactly what the controller has to cancel
  out. `+x` = face on the right, `+y` = face **lower** (in an image, y goes
  down).
- In the saved image: the followed face is **green**, the others **gray**,
  and a **red cross** marks the center of the image.
