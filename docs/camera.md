# The camera with libcamera

> Learning document of the OwlSight project. It explains how an image
> travels from the sensor to the main loop, and how
> `src/vision/camera.cpp` works.

---

## 0. Glossary

| Word | Simple definition |
|---|---|
| **Sensor** | The chip that captures light (here an OmniVision **OV5647**, 5 megapixels). It does not see color: it only measures an amount of light per pixel. |
| **Bayer** | The checkerboard of small red, green and blue filters laid on the sensor. Each pixel only sees **one** color. The raw output is a mosaic. |
| **ISP** | *Image Signal Processor*. A dedicated circuit of the Pi's chip (**not the CPU**) that turns the Bayer mosaic into a real color image, sets the exposure and scales the image down. |
| **Sensor mode** | A way of reading the sensor offered by its driver (size and maximum speed). For 320×240, libcamera picks the 640×480 mode at 58.9 fps, then the ISP scales down. |
| **Exposure** | The time during which the sensor gathers light for one image. Longer = brighter image, but fewer images per second possible. |
| **fps** | *Frames per second*. |
| **Buffer** | A memory area that holds **one** image. |
| **Stride** | The number of bytes of one image line **in memory**. It can be larger than `width × 3` (lines aligned for the hardware). |
| **BGR** | The order of a pixel's 3 bytes: Blue, Green, Red. This is the order OpenCV uses. |
| **Request** | An "order form": "fill this buffer with the next image". |
| **Callback** | A function handed to someone else, so that **they** call it later (here: libcamera calls the program when an image is ready). |
| **Asynchronous** | Placing an order and carrying on, instead of waiting for the answer on the spot. The answer comes later, through a callback. |
| **Thread** | A thread of execution. A program can have several, running **at the same time**. |
| **Mutex** | A lock: only one thread at a time can hold it. Used to protect shared data. |
| **Condition variable** | A "doorbell": a thread sleeps while waiting, another one wakes it up when there is something new. |
| **mmap** | System call that makes a memory area (here, a kernel buffer) readable by the program, as if it were a plain array. |

---

## 1. The journey of an image

```
 ┌──────────┐  Bayer mosaic     ┌────────────────────────┐  BGR image    ┌─────────────┐
 │ Sensor   │ ────────────────► │ ISP (the Pi's chip)    │ ────────────► │ Buffer in   │
 │ OV5647   │  10 bits/pixel    │ - colors (demosaicing) │  320×240      │ memory      │
 │          │  over the CSI cable│ - auto exposure       │               │ (kernel)    │
 └──────────┘                   │ - white balance        │               └──────┬──────┘
                                │ - downscaling          │                      │ mmap
                                └────────────────────────┘                      ▼
                                                                          the program
```

All the heavy work (colors, scaling) is done by the ISP, a dedicated
circuit. The CPU only **copies** the finished image (~0.1 ms).

---

## 2. libcamera's objects

| Object | Role | Analogy |
|---|---|---|
| `CameraManager` | Entry point: lists the cameras. Must outlive everything else. | The shop's front desk |
| `Camera` | A camera. It is **reserved** (`acquire`) for exclusive use. | The counter you book |
| `CameraConfiguration` | What we want: size, format, number of buffers. `validate()` **corrects** whatever is impossible. | The order form |
| `Stream` | A stream of images coming out of the ISP (only one is used). | A conveyor belt |
| `FrameBufferAllocator` | Creates the buffers of a stream. | The tray store |
| `FrameBuffer` | A buffer = the memory of one image. | A tray |
| `Request` | An order form, attached to a buffer. | A ticket stapled to a tray |
| `ControlList` | Settings (here: the frame rate range). | The order's options |

---

## 3. Startup, step by step (`Camera` constructor)

```
 1. CameraManager::start()      → libcamera lists the cameras
 2. camera->acquire()           → the 1st camera is reserved
 3. generateConfiguration()     → form pre-filled for a "viewfinder" use
    + size 320×240, format RGB888 (= BGR, see §7), 4 buffers
    + validate()                → any change of size/format is refused
    + camera->configure()
 4. FrameBufferAllocator        → 4 buffers created, then mmap (see §8)
 5. createRequest() × 4         → one order form per buffer
 6. requestCompleted.connect()  → "call onRequestCompleted() for every image"
 7. camera->start(controls)     → the 30–60 fps range (see §9)
    + queueRequest() × 4        → the 4 forms are sent
```

---

## 4. The request cycle

```
         ┌──────────────────────────────────────────────────────────────┐
         │                                                              │
         ▼                                                              │
 ┌───────────────┐  queueRequest()  ┌────────────┐   image ready   ┌────┴─────────────┐
 │ Empty request │ ───────────────► │  libcamera │ ──────────────► │ onRequest-       │
 │ (+ its buffer)│                  │  + ISP     │                 │ Completed()      │
 └───────────────┘                  │  fills it  │                 │ (the callback)   │
                                    └────────────┘                 └────┬─────────────┘
                                                                        │ 1. copies the image
                                                                        │ 2. reuse()
                                                                        └─ 3. queueRequest()
```

- The 4 requests go round in a loop: while one is being read, the ISP fills
  the next one.
- **If a request were never put back in the queue**, libcamera would end up
  with no empty buffer left, and the stream would stop.
- On stop (`camera->stop()`), the requests still pending come back with the
  status `RequestCancelled`: the callback ignores them.

---

## 5. Two threads, one mailbox

libcamera calls the callback **from its own thread**. So two threads touch
the same data:

```
 libcamera thread (callback)                Main thread (the loop)
 ───────────────────────────                ──────────────────────
 image no. 41 ready                         waitForFrame(): sleeping...
   copy → lock → drop off → unlock ─────┐
   ring 🔔 ──────────────────────────────┼──► wakes up, takes image 41
   give the request back                │    detection (≈ 25 ms)
 image no. 42 ready                     │    ...
   copy → drop off (replaces 41) ───────┤    ...
 image no. 43 ready                     │    ...
   copy → drop off (replaces 42) ───────┘    waitForFrame() → takes image 43
                                             (42 was never read: no matter,
                                              only the latest one counts)
```

This "mailbox" holds **a single image**: dropping off a new one replaces the
previous one. It is not a queue: if detection falls behind, old images are
overwritten instead of piling up, so the arm always reacts to what the
camera sees *now*.

### The danger: the *data race*

If the callback writes into the mailbox **while** the loop reads it, the
loop can get a half-modified object. This bug is sneaky: it only happens at
the wrong moment, rarely, and never while you are looking for it.

### The lock: `std::mutex`

```cpp
{
    std::lock_guard lock(mutex_);   // takes the lock (waits if already taken)
    latest_ = std::move(copy);
    ++received_;
}                                   // end of block: the lock is released (RAII!)
```

`std::lock_guard` is **RAII** again: it takes the lock when it is created
and releases it when it is destroyed, even if an exception is thrown. It is
impossible to forget to unlock.

**Rule**: hold the lock as briefly as possible. This is why the image is
copied **before** taking the lock; under the lock, only a pointer is
swapped.

### The doorbell: `std::condition_variable`

```cpp
// Main loop side (waitForFrame)
std::unique_lock lock(mutex_);
newFrame_.wait_for(lock, timeout, [this] { return received_ != delivered_; });

// Callback side
newFrame_.notify_one();   // 🔔
```

- `wait_for` **releases the lock and puts the thread to sleep** (0 % CPU)
  until the bell rings or the timeout expires. On waking up, it takes the
  lock again.
- The condition `[this] { return received_ != delivered_; }` is a
  **lambda**: a small function written in place. It answers "is there an
  image I have not delivered yet?". It is essential, because a thread can
  wake up **for no reason** (*spurious wake-up*, a real phenomenon); so the
  condition is always checked again.
- `unique_lock` (instead of `lock_guard`) is needed here because `wait_for`
  must be able to **release and take back** the lock.

---

## 6. The copy, and why it is safe

In the callback, the image is copied, then the request is given back
**immediately**. libcamera always gets its buffers back without waiting for
the detection.

```cpp
const cv::Mat view(size_, CV_8UC3, pixels, stride_); // a "view": points to the buffer, copies nothing
cv::Mat copy = view.clone();                         // the real copy (230 KB, ~0.1 ms)
```

### `cv::Mat` shares its memory

A `cv::Mat` is a small label that points to pixels. Copying the label
(`frame = latest_`) **does not copy the pixels**: both labels point to the
same memory, and a counter keeps track of how many labels use it. The memory
is freed when the last label disappears. This is called **reference
counting**.

```
 callback:  latest_ ──► [image 41]
 loop    :  frame = latest_          →  latest_ ──► [image 41] ◄── frame   (counter = 2)
 callback:  latest_ = image 42       →  latest_ ──► [image 42]
                                                    [image 41] ◄── frame   (counter = 1)
```

The key point: the callback **never rewrites** an existing image, it always
creates a **new** one (`clone()`). The image the loop is analyzing can
therefore never change under its feet.

`std::move(copy)` "moves" the label instead of copying it: `latest_` takes
over the pixels of `copy`, and `copy` becomes empty. It is faster than
copying a label (no counter to update).

---

## 7. The format name trap: RGB888 = BGR

OpenCV (and YuNet) want a pixel's bytes in the order **B, G, R**. In
libcamera, the format that stores the bytes in this order is called…
`RGB888`. The name describes the pixel read as **a 24-bit number** on a
"little-endian" processor (least significant byte first), hence the
reversed order in memory:

```
 libcamera RGB888 format, one pixel in memory:
   byte 0    byte 1    byte 2
   [  B  ]   [  G  ]   [  R  ]     ← exactly OpenCV's BGR
```

It is requested directly from the ISP: **no color conversion** on the CPU.
(The old Python version received RGBA and converted every image with
`cvtColor`.)

Checked by testing: the colors of `camera_test` are identical to those of
`rpicam-still`.

---

## 8. Reading the pixels: `mmap` and the stride

The buffers belong to the **Linux kernel** (memory shared with the ISP).
The program only receives a file descriptor (`fd`, as for I2C) that refers
to this memory. To read the pixels, it is "mapped" into the program's own
memory, once and for all at startup:

```cpp
void* address = ::mmap(nullptr, length, PROT_READ, MAP_SHARED, plane.fd.get(), 0);
//                     where?   size    read-only  shared     which buffer   from the start
```

After that, `address` is an ordinary pointer: reading `address[i]` reads
directly the memory where the ISP wrote the image. The mapping is undone
with `munmap` on stop.

### The stride

In memory, each line of the image can be followed by padding bytes (the
hardware prefers lines aligned on certain sizes):

```
 ← width × 3 bytes (useful pixels)    → ←  padding    →
 ┌────────────────────────────────────┬───────────────┐
 │ line 0                             │ ░░░░░░░░░░░░░ │
 │ line 1                             │ ░░░░░░░░░░░░░ │
 └────────────────────────────────────┴───────────────┘
 ←─────────────────── stride (bytes per line) ───────→
```

The stride is passed to `cv::Mat` so that OpenCV skips the padding. Without
it, the image would be "slanted" (each line shifted a bit more than the
previous one). At 320×240, 320 × 3 = 960 bytes, already well aligned: no
padding, but the code stays correct in every case.

---

## 9. The frame rate range

An image cannot be exposed longer than the interval between two images:

```
 60 fps → one image every 16.7 ms → max exposure ≈ 16.7 ms (dark image in low light)
 30 fps → one image every 33.3 ms → max exposure ≈ 33.3 ms (2× more light)
```

libcamera is given a **range** (the `FrameDurationLimits` control, in
microseconds):

```
 min duration = 1,000,000 / 60 = 16,666 µs   (at most 60 fps)
 max duration = 1,000,000 / 30 = 33,333 µs   (at least 30 fps)
```

The automatic exposure picks within this range by itself: fast when there is
light, slower when it is dark.

Example measured in a very dark room: libcamera drops to **31.9 fps**, and
the image stays almost black, exactly as with `rpicam-still`. It is the
light that is missing, not the code.

---

## 10. Stopping and errors

`cleanup()` undoes everything, **in the reverse order** of startup:

```
 stop()          → the pending requests come back "cancelled"
 disconnect()    → no more callbacks
 munmap()        → end of the memory mappings
 requests, buffers, release(), manager->stop()
```

It is called by the destructor, **and** by the constructor if it fails
halfway. Reminder: if a constructor throws an exception, the destructor
does not run. Without this `try { ... } catch (...) { cleanup(); throw; }`,
an error at step 5 would leave the camera reserved, and no program could use
it until this one restarted.

`throw;` on its own **rethrows the same exception**: clean up, then let the
error travel up to the caller normally.

### A race on stop (bug found and fixed)

The first version sometimes printed, on exit:
`ERROR Camera ... Stopping state trying queueRequest()`. Two threads were
crossing paths:

```
 main thread                        libcamera thread (callback)
 ───────────                        ───────────────────────────
                                    an image completes
 cleanup() → camera_->stop()        copies the image...
   the camera enters "Stopping"
                                    queueRequest()  ← too late! ERROR
```

This is a **race condition**: the result depends on which thread gets there
first. The fix is a `requeue_` flag, **protected by the same mutex**:

```
 callback :   lock ; if requeue_ → queueRequest() ; unlock
 cleanup():   lock ; requeue_ = false ; unlock ; then stop()
```

As both go through the lock, only two orders are possible:
- the callback takes the lock first: the camera is still running (stop() has
  not been called yet), so requeuing is valid;
- `cleanup()` takes it first: the callback sees `requeue_ == false` and
  requeues nothing.

Important detail: `cleanup()` **releases the lock before** calling `stop()`.
`stop()` waits for the running callbacks to finish; if the lock were kept,
the callback would wait for the lock, and `stop()` would wait for the
callback. Each would wait for the other forever: this is a **deadlock**.

---

## 11. The header file does not depend on libcamera

In `camera.hpp`, you find:

```cpp
namespace libcamera {
class Camera;
class Request;
...
}
```

These are **forward declarations**: they tell the compiler "these classes
exist", without showing their content. That is enough as long as only
**pointers** to them are handled. Only `camera.cpp` includes libcamera's
real headers.

The consequence, visible in `CMakeLists.txt`:

```cmake
target_link_libraries(bigbrother_vision
    PUBLIC ${OpenCV_LIBS}          # camera.hpp uses cv::Mat → users need it
    PRIVATE PkgConfig::LIBCAMERA   # hidden in camera.cpp → users don't need it
)
```

The rest of the program compiles faster and never "sees" libcamera.

### pkg-config

libcamera does not provide a file for CMake's `find_package`, but one for
**pkg-config**: a small tool that answers the question "which build
settings are needed to use this library?". To try it:
`pkg-config --cflags --libs libcamera`. CMake asks it the question with
`pkg_check_modules`, and stores the answer in a `PkgConfig::LIBCAMERA`
target.

---

## 12. Testing

```bash
./build/camera_test                 # 5 s of capture, image in build/camera_test.jpg
./build/camera_test /tmp/img.jpg    # or elsewhere
```

It prints the fps received from libcamera, the fps delivered to the loop,
the average of each color, and saves the last image.
