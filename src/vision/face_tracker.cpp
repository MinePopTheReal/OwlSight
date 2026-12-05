#include "vision/face_tracker.hpp"

#include <algorithm>
#include <stdexcept>

namespace bigbrother {

namespace {

// Squared distance: enough to compare distances, and avoids a square root.
float squaredDistance(cv::Point2f a, cv::Point2f b)
{
    const cv::Point2f d = a - b;
    return d.dot(d);
}

} // namespace

FaceTracker::FaceTracker(const FaceTrackerConfig& config)
    : config_(config)
{
    if (config_.forgetAfter.count() < 0) {
        throw std::invalid_argument("face tracker: forgetAfter must be >= 0");
    }
}

std::optional<Face> FaceTracker::update(const std::vector<Face>& faces, Clock::time_point now)
{
    if (faces.empty()) {
        // Keep the lock during short losses, drop it after a long one.
        if (last_ && now - lastSeen_ > config_.forgetAfter) {
            reset();
        }
        return std::nullopt;
    }

    std::vector<Face>::const_iterator chosen;
    if (last_) {
        // Locked: follow the face nearest to where our person was.
        const cv::Point2f previous = last_->center;
        chosen = std::ranges::min_element(faces, {}, [previous](const Face& face) {
            return squaredDistance(face.center, previous);
        });
    } else {
        // Not locked yet: start with the largest (closest) face.
        chosen = std::ranges::max_element(faces, {}, [](const Face& face) { return face.box.area(); });
    }

    last_ = *chosen;
    lastSeen_ = now;
    return last_;
}

void FaceTracker::reset()
{
    last_.reset();
}

} // namespace bigbrother
