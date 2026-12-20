#include "tracker.h"

#include <algorithm>
#include <tuple>

namespace {

constexpr float kPlaceError = 1.0f / 20, kSpeedError = 1.0f / 160;
// Least overlap of a prediction with a strong and a weak detection
constexpr float kOverlap = 0.2f, kWeakOverlap = 0.5f;
constexpr int kMaxMissed = 30;

float Square(float x) { return x * x; }

float Overlap(const Box& a, const Box& b) {
  const float w = std::min(a.right, b.right) - std::max(a.left, b.left);
  const float h = std::min(a.bottom, b.bottom) - std::max(a.top, b.top);
  if (w <= 0 || h <= 0) return 0;
  return w * h /
         ((a.right - a.left) * (a.bottom - a.top) +
          (b.right - b.left) * (b.bottom - b.top) - w * h);
}

std::array<float, 4> Values(const Box& b) {
  const float w = b.right - b.left, h = std::max(b.bottom - b.top, 1e-6f);
  return {(b.left + b.right) / 2, (b.top + b.bottom) / 2, w / h, h};
}

// Gives each track at most one detection, the best overlaps first. Returns the
// detections that no track took.
std::vector<Box> Match(const std::vector<Track*>& tracks,
                       const std::vector<Box>& found, float least) {
  std::vector<std::tuple<float, size_t, size_t>> pairs;
  for (size_t t = 0; t < tracks.size(); ++t) {
    const Box place = tracks[t]->Predicted();
    for (size_t f = 0; f < found.size(); ++f) {
      const float overlap = Overlap(place, found[f]);
      if (overlap >= least) pairs.emplace_back(overlap, t, f);
    }
  }
  std::sort(pairs.rbegin(), pairs.rend());
  std::vector<bool> has(tracks.size()), taken(found.size());
  for (const auto& [overlap, t, f] : pairs) {
    if (has[t] || taken[f]) continue;
    has[t] = taken[f] = true;
    tracks[t]->Update(found[f]);
  }
  std::vector<Box> rest;
  for (size_t f = 0; f < found.size(); ++f)
    if (!taken[f]) rest.push_back(found[f]);
  return rest;
}

}  // namespace

Track::Track(const Box& box) : box_(box) {
  const std::array<float, 4> values = Values(box);
  const float h = values[kHeight];
  for (int i = 0; i < kValues; ++i) {
    const float place = i == kAspect ? 1e-2f : 2 * kPlaceError * h;
    const float speed = i == kAspect ? 1e-5f : 10 * kSpeedError * h;
    filters_[i] = {values[i], 0, Square(place), 0, Square(speed)};
  }
}

void Track::Predict() {
  const float h = filters_[kHeight].value;
  for (int i = 0; i < kValues; ++i) {
    Filter& f = filters_[i];
    const float place = i == kAspect ? 1e-2f : kPlaceError * h;
    const float speed = i == kAspect ? 1e-5f : kSpeedError * h;
    f.value += f.speed;
    f.value_variance += 2 * f.covariance + f.speed_variance + Square(place);
    f.covariance += f.speed_variance;
    f.speed_variance += Square(speed);
  }
  ++missed;  // until Update()
}

void Track::Update(const Box& box) {
  const std::array<float, 4> values = Values(box);
  const float h = filters_[kHeight].value;
  for (int i = 0; i < kValues; ++i) {
    Filter& f = filters_[i];
    const float error = i == kAspect ? 1e-1f : kPlaceError * h;
    const float sum = f.value_variance + Square(error);
    const float gain = f.value_variance / sum, speed_gain = f.covariance / sum;
    const float surprise = values[i] - f.value;
    f.value += gain * surprise;
    f.speed += speed_gain * surprise;
    f.speed_variance -= speed_gain * f.covariance;
    f.covariance -= gain * f.covariance;
    f.value_variance -= gain * f.value_variance;
  }
  box_ = box;
  ++hits;
  missed = 0;
}

Box Track::Predicted() const {
  const float h = filters_[kHeight].value, w = filters_[kAspect].value * h;
  const float x = filters_[kX].value, y = filters_[kY].value;
  return {x - w / 2, y - h / 2, x + w / 2, y + h / 2, box_.score};
}

void Tracker::Update(const std::vector<Box>& found) {
  std::vector<Box> strong, weak;
  for (const Box& b : found) (b.score >= high_ ? strong : weak).push_back(b);
  std::vector<Track*> all, left;
  for (Track& t : tracks_) {
    t.Predict();
    all.push_back(&t);
  }
  const std::vector<Box> unknown = Match(all, strong, kOverlap);
  for (Track* t : all)
    if (t->missed) left.push_back(t);
  Match(left, weak, kWeakOverlap);

  tracks_.erase(std::remove_if(tracks_.begin(), tracks_.end(),
                               [](const Track& t) {
                                 return t.missed > kMaxMissed ||
                                        (t.hits == 1 && t.missed);
                               }),
                tracks_.end());
  for (const Box& b : unknown) tracks_.emplace_back(b);
}
