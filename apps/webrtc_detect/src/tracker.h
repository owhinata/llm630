// Follows objects from picture to picture, in the manner of ByteTrack.
#ifndef APPS_WEBRTC_DETECT_SRC_TRACKER_H_
#define APPS_WEBRTC_DETECT_SRC_TRACKER_H_

#include <array>
#include <vector>

struct Box {
  float left, top, right, bottom;  // pixels
  float score;
};

// One object. A Kalman filter with constant speed follows the centre, the
// proportions and the height of its box.
class Track {
 public:
  explicit Track(const Box& box);
  void Predict();
  void Update(const Box& box);
  Box Predicted() const;

  const Box& box() const { return box_; }  // the last one that was detected
  int hits = 1;                            // pictures with the object
  int missed = 0;  // pictures since it was last detected
  int face = -1;   // for the user of the tracker

 private:
  // The four values do not depend on each other, so each has its own filter.
  struct Filter {
    float value, speed;
    float value_variance, covariance, speed_variance;
  };
  enum { kX, kY, kAspect, kHeight, kValues };
  std::array<Filter, kValues> filters_;
  Box box_;
};

class Tracker {
 public:
  // Detections with a score of at least `high` can start a track; weaker ones
  // only extend one.
  explicit Tracker(float high) : high_(high) {}

  // Updates the tracks with the detections of the next picture. A new track
  // that is not found again in the second picture was noise and ends.
  void Update(const std::vector<Box>& found);
  std::vector<Track>& tracks() { return tracks_; }

 private:
  const float high_;
  std::vector<Track> tracks_;
};

#endif  // APPS_WEBRTC_DETECT_SRC_TRACKER_H_
