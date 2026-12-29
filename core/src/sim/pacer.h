#pragma once

#include <algorithm>

namespace dt {

// Decides when the next tick is due. After a stall it drops the time it would otherwise have to catch up.
class Pacer {
 public:
  static constexpr double kMostBehind = 0.1;  // s

  Pacer(double now, double interval) : next_(now + interval), interval_(interval) {}

  bool due(double now) {
    next_ = std::max(next_, now - kMostBehind + interval_);
    return now >= next_;
  }
  double next() const { return next_; }
  // Returns the time the tick was meant for.
  double take() {
    const double planned = next_;
    next_ += interval_;
    return planned;
  }

 private:
  double next_, interval_;
};

}  // namespace dt
