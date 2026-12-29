#include "game/input_shaper.h"

#include <algorithm>
#include <cmath>

namespace dt {

namespace {

constexpr float kSteerFastSpeed = 120 / 3.6f;
constexpr float kStandingSpeed = 1.0f;
constexpr float kGetAwaySpeed = 3.0f;  // m/s
constexpr float kTriedInVain = 0.5f;   // s
constexpr float kBogged = 0.2f;        // m, deeper than wheels stand in sand and firm mud, where full power gets away
constexpr float kHoldTime = 0.6f;  // s before a brake key held through the stop backs up

float safe(float value, float low, float high) {
  return std::isfinite(value) ? std::clamp(value, low, high) : 0.0f;
}

bool pressed(uint8_t button, bool& held) {
  const bool edge = button && !held;
  held = button != 0;
  return edge;
}

float move(float value, float target, float distance) {
  return std::abs(target - value) <= distance ? target : value + std::copysign(distance, target - value);
}

// Moves towards the target at one rate below the knee and another above it. The crossing is solved
// inside the step, so the result does not depend on the step length.
float move_with_knee(float value, float target, float knee, float rate_below, float rate_above, float dt) {
  const float corner = std::clamp(knee, std::min(value, target), std::max(value, target));
  const float first = std::max(value, corner) > knee ? rate_above : rate_below;
  const float second = std::max(target, corner) > knee ? rate_above : rate_below;
  const float time_to_corner = std::abs(corner - value) / first;
  if (time_to_corner >= dt) return move(value, corner, first * dt);
  return move(corner, target, second * (dt - time_to_corner));
}

}  // namespace

InputShaper::InputShaper(Tuning& tuning)
    // The ranges keep tap_time below full_time.
    : tap_level_(tuning.add("input.throttle_tap_level", "input", 0.35f, 0.1f, 0.9f)),
      tap_time_(tuning.add("input.throttle_tap_time", "input", 0.1f, 0.02f, 0.3f)),
      full_time_(tuning.add("input.throttle_full_time", "input", 0.6f, 0.35f, 2.0f)),
      release_time_(tuning.add("input.throttle_release_time", "input", 0.35f, 0.02f, 1.0f)),
      drop_time_(tuning.add("input.throttle_drop_time", "input", 0.15f, 0.02f, 1.0f)),
      brake_time_(tuning.add("input.brake_time", "input", 0.2f, 0.02f, 1.0f)),
      rocking_level_(tuning.add("input.throttle_rocking_level", "input", 0.2f, 0.05f, 1.0f)),
      rocking_end_speed_(tuning.add("input.rocking_end_speed", "input", 14, 3, 50)),
      steer_time_slow_(tuning.add("input.steer_time_slow", "input", 0.35f, 0.05f, 2.0f)),
      steer_time_fast_(tuning.add("input.steer_time_fast", "input", 0.9f, 0.05f, 3.0f)),
      steer_lock_fast_(tuning.add("input.steer_lock_fast", "input", 0.5f, 0.1f, 1.0f)),
      steer_return_(tuning.add("input.steer_return", "input", 1.8f, 0.5f, 5.0f)) {}

DriveInput InputShaper::step(const dt_input& input, const Motion& motion, float dt) {
  DriveInput out;
  out.reset = pressed(input.reset, reset_held_);
  out.next_camera = pressed(input.next_camera, camera_held_);
  if (pressed(input.low_range, low_range_held_)) low_range_ = !low_range_;
  if (pressed(input.diff_lock, diff_lock_held_)) diff_lock_ = !diff_lock_;

  if (out.reset) {
    throttle_ = brake_ = steer_ = 0;
    backing_ = braking_ = going_ = false;
    tried_ = 0;
  }
  if (input.digital) {
    const bool sound = std::isfinite(motion.forward) && std::isfinite(motion.over_ground) && std::isfinite(motion.sunk);
    shape_keys(input, sound ? motion : Motion(0), dt);
  } else {
    throttle_ = safe(input.throttle, 0, 1);
    brake_ = safe(input.brake, 0, 1);
    steer_ = safe(input.steer, -1, 1);
    backing_ = going_ = false;
    tried_ = 0;
  }

  out.throttle = throttle_;
  out.brake = brake_;
  out.measured_brake = input.digital != 0;
  out.steer = steer_;
  out.handbrake = safe(input.handbrake, 0, 1);
  out.low_range = low_range_;
  out.diff_lock = diff_lock_;
  out.reverse = backing_ || input.reverse;
  return out;
}

void InputShaper::shape_keys(const dt_input& input, const Motion& motion, float dt) {
  const float speed = motion.forward;
  const float forward_key = safe(input.throttle, 0, 1);
  const float backward_key = safe(input.brake, 0, 1);

  const bool moving = motion.over_ground >= kStandingSpeed;
  // Rolling straight back, a new press of the brake key goes on that way.
  const bool rolling_back = speed < -0.7f * motion.over_ground;
  if (backward_key == 0) {
    braking_ = false;
  } else if (speed >= kStandingSpeed || (moving && (braking_ || (!backing_ && !rolling_back)))) {
    braking_ = true;
    stopped_ = 0;
  }

  const bool was_backing = backing_;
  if (input.reverse) {
    backing_ = false;
  } else if (backward_key > 0 && forward_key == 0 && speed < kStandingSpeed && !(braking_ && moving)) {
    stopped_ += dt;
    if (!braking_ || stopped_ >= kHoldTime || tried_ > kTriedInVain) backing_ = true;
  } else if (forward_key > 0 && backward_key == 0 && speed > -kStandingSpeed) {
    backing_ = false;
  }
  if (motion.over_ground > kGetAwaySpeed) tried_ = 0;
  const bool turned = backing_ != was_backing;
  if (turned) throttle_ = brake_ = 0;

  float go = backing_ ? backward_key : forward_key;
  const float stop = backing_ ? forward_key : backward_key;
  if (go > 0) {
    if (turned || !going_) {
      const bool rocking = turned && tried_ > kTriedInVain, bogged = backing_ && !moving && motion.sunk > kBogged;
      start_level_ = rocking ? *rocking_level_ : bogged ? *tap_level_ : 1.0f;
    }
    tried_ += dt;
    go = std::min(go, std::lerp(start_level_, 1.0f, std::min(std::abs(speed) / *rocking_end_speed_, 1.0f)));
  }
  going_ = go > 0;

  if (stop > 0) {
    throttle_ = 0;
  } else {
    const float level = *tap_level_;
    const bool rising = go > throttle_;
    const float below = level / (rising ? *tap_time_ : *release_time_);
    const float above = (1 - level) / (rising ? *full_time_ - *tap_time_ : *drop_time_);
    throttle_ = move_with_knee(throttle_, go, level, below, above, dt);
  }
  brake_ = move(brake_, stop, dt / *brake_time_);

  const float s = std::min(std::abs(speed) / kSteerFastSpeed, 1.0f);
  const float fast = s * s * (3 - 2 * s);
  const float lock = std::lerp(1.0f, *steer_lock_fast_, fast);
  const float outward = lock / std::lerp(*steer_time_slow_, *steer_time_fast_, fast);
  const float inward = outward * *steer_return_;
  const float target = safe(input.steer, -1, 1) * lock;
  // Mirrored so that the target is never negative: everything below zero is on the way back.
  const float side = target != 0 ? std::copysign(1.0f, target) : std::copysign(1.0f, steer_);
  const float value = steer_ * side, goal = target * side;
  steer_ = side * move_with_knee(value, goal, 0, inward, value > goal ? inward : outward, dt);
}

}  // namespace dt
