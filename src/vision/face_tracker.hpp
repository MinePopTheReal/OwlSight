#pragma once

#include "vision/face_detector.hpp"

#include <chrono>
#include <optional>
#include <vector>

namespace bigbrother {

struct FaceTrackerConfig {
    // If no face at all is seen for this long, the tracked face is forgotten
    // and the next one is chosen from scratch (the largest).
    std::chrono::milliseconds forgetAfter{500};
};

// Chooses, among the detected faces, the one to follow, and stays "locked"
// on the same person from one image to the next:
//   - nothing tracked yet  -> take the largest face (the closest person);
//   - already tracking     -> take the face nearest to the previous position.
// A short loss (blink, head turned) does not break the lock; a loss longer
// than `forgetAfter` does.
class FaceTracker {
public:
    using Clock = std::chrono::steady_clock;

    explicit FaceTracker(const FaceTrackerConfig& config = {});

    // Feeds the faces of a new image, taken at `now`. Returns the face to
    // follow, or nothing if there is no face in this image.
    std::optional<Face> update(const std::vector<Face>& faces, Clock::time_point now);

    // Forgets the tracked face.
    void reset();

    [[nodiscard]] bool isLocked() const { return last_.has_value(); }

private:
    FaceTrackerConfig config_;
    std::optional<Face> last_;   // face followed in the previous images
    Clock::time_point lastSeen_; // when it was last seen
};

} // namespace bigbrother
