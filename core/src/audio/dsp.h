#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dt::dsp {

// Parameters change once per this many samples and move in a straight line in between.
constexpr int kControlSamples = 32;

// One-pole approach to a target, sampled as straight pieces.
class Smooth {
 public:
  void jump(float target) { goal_ = value_ = target; step_ = 0; }
  void aim(float target, float share) {
    goal_ += (target - goal_) * share;
    step_ = (goal_ - value_) / kControlSamples;
  }
  float next() { return value_ += step_; }
  float goal() const { return goal_; }

 private:
  float goal_ = 0, value_ = 0, step_ = 0;
};

// State variable filter in the trapezoidal form, which stays stable while its frequency moves.
class Filter {
 public:
  void tune(float hz, float q, float rate) {
    const float g = std::tan(std::numbers::pi_v<float> * std::clamp(hz, 10.0f, 0.45f * rate) / rate);
    k_ = 1 / q;
    a1_ = 1 / (1 + g * (g + k_));
    a2_ = g * a1_;
    a3_ = g * a2_;
  }
  float low(float x) { return run(x).low; }
  // Gain 1 at the centre.
  float band(float x) { return k_ * run(x).band; }

 private:
  struct Out { float band, low; };
  Out run(float x) {
    const float v3 = x - s2_;
    const float band = a1_ * s1_ + a2_ * v3;
    const float low = s2_ + a2_ * s1_ + a3_ * v3;
    s1_ = 2 * band - s1_;
    s2_ = 2 * low - s2_;
    return {band, low};
  }

  float k_ = 1, a1_ = 0, a2_ = 0, a3_ = 0, s1_ = 0, s2_ = 0;
};

// One hump over 0..1 that starts and ends at zero, so its height may change between humps unheard.
// A skew below 1 moves the top towards the start.
inline float hump(float phase, float skew, float sharpness) {
  const float s = std::sin(std::numbers::pi_v<float> * std::pow(phase, skew));
  return std::pow(std::max(s, 0.0f), sharpness);
}

}  // namespace dt::dsp
