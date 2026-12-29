#include "game/camera.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace dt {

namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kFovFastSpeed = 170 / 3.6;
constexpr double kLookSmoothing = 0.12, kLiftSmoothing = 0.15;
constexpr double kLookYaw = 2.1, kLookPitch = 0.45;
constexpr double kMinHeight = 0.3;

Quat yaw_pitch(double yaw, double pitch) {
  return Quat::from_axis_angle({0, 1, 0}, yaw) * Quat::from_axis_angle({1, 0, 0}, pitch);
}

double decay(double dt, double time_constant) { return std::exp(-dt / time_constant); }

double horizontal_speed(const CameraTarget& t) { return std::hypot(t.velocity.x, t.velocity.z); }

// Keeps the previous heading while the truck points almost straight up or down.
double heading_of(const Quat& rotation, double previous) {
  const Vec3 forward = rotation * Vec3{0, 0, -1};
  if (std::hypot(forward.x, forward.z) < 0.2) return previous;
  return previous + std::remainder(std::atan2(-forward.x, -forward.z) - previous, 2 * kPi);
}

double highest_ground(const CameraTarget& target, const Vec3& p) {
  constexpr double r = 0.35;
  double ground = target.ground_height(p.x, p.z);
  for (const auto& [dx, dz] : {std::pair{r, 0.0}, {-r, 0.0}, {0.0, r}, {0.0, -r}}) {
    ground = std::max(ground, target.ground_height(p.x + dx, p.z + dz));
  }
  return ground;
}

bool usable(const CameraTarget& t) {
  return is_finite(t.position) && is_finite(t.velocity) && std::isfinite(dot(t.rotation, t.rotation)) &&
         std::isfinite(t.look_x) && std::isfinite(t.look_y);
}

}  // namespace

// Solved exactly for a target moving at constant speed within the step, so it is stable for any step
// length and nearly independent of it.
void Camera::Follower::step(double from, double to, double stiffness, bool lags_in_steady_motion, double dt) {
  const double target_rate = (to - from) / dt;
  const double lag = lags_in_steady_motion ? 2 * target_rate / stiffness : 0;
  const double offset = value - (from - lag);
  const double slope = rate - target_rate + stiffness * offset;
  const double k = std::exp(-stiffness * dt);
  value = to - lag + (offset + slope * dt) * k;
  rate = target_rate + (slope - stiffness * (offset + slope * dt)) * k;
}

Camera::Camera(Tuning& tuning)
    : distance_(tuning.add("camera.distance", "camera", 5.9f, 4.0f, 12.0f)),
      height_(tuning.add("camera.height", "camera", 1.4f, 0.3f, 5.0f)),
      look_height_(tuning.add("camera.look_height", "camera", 0.7f, 0.0f, 2.0f)),
      pull_in_(tuning.add("camera.pull_in", "camera", 0.12f, 0.0f, 0.3f)),
      follow_(tuning.add("camera.follow", "camera", 3.5f, 1.0f, 15.0f)),
      turn_(tuning.add("camera.turn", "camera", 6.0f, 1.0f, 20.0f)),
      bonnet_up_(tuning.add("camera.bonnet_up", "camera", 0.8f, 0.3f, 1.5f)),
      bonnet_forward_(tuning.add("camera.bonnet_forward", "camera", 0.75f, -0.5f, 2.0f)),
      bonnet_smoothing_(tuning.add("camera.bonnet_smoothing", "camera", 0.04f, 0.005f, 0.3f)),
      fov_slow_(tuning.add("camera.fov_slow", "camera", 62.0f, 40.0f, 90.0f)),
      fov_fast_(tuning.add("camera.fov_fast", "camera", 78.0f, 40.0f, 100.0f)),
      fov_smoothing_(tuning.add("camera.fov_smoothing", "camera", 0.25f, 0.01f, 2.0f)),
      stretch_(tuning.add("camera.stretch", "camera", 1.5f, 0.1f, 3.0f)),
      clearance_(tuning.add("camera.clearance", "camera", 1.0f, 0.3f, 3.0f)) {}

void Camera::start(const CameraTarget& t) {
  started_ = true;
  previous_position_ = t.position;
  previous_rotation_ = bonnet_rotation_ = t.rotation;
  previous_heading_ = heading_of(t.rotation, 0);
  x_ = {t.position.x, t.velocity.x};
  y_ = {t.position.y, t.velocity.y};
  z_ = {t.position.z, t.velocity.z};
  heading_ = {previous_heading_, 0};
  look_x_ = t.look_x;
  look_y_ = t.look_y;
  speed_ = previous_speed_ = horizontal_speed(t);
  lift_ = 0;
}

CameraPose Camera::step(const CameraTarget& t, float step) {
  if (!usable(t)) return pose_;
  if (t.next_view) view_ = view_ == CameraView::chase ? CameraView::bonnet : CameraView::chase;

  const double dt = step;
  double lift_kept = 1;
  if (!started_ || t.cut) {
    start(t);
    lift_kept = 0;
  } else if (dt > 0) {
    x_.step(previous_position_.x, t.position.x, *follow_, false, dt);
    y_.step(previous_position_.y, t.position.y, *follow_, false, dt);
    z_.step(previous_position_.z, t.position.z, *follow_, false, dt);
    const double heading = heading_of(t.rotation, previous_heading_);
    heading_.step(previous_heading_, heading, *turn_, true, dt);

    // Averaging both ends of the step keeps these filters independent of the step length.
    const Quat middle = slerp(previous_rotation_, t.rotation, 0.5);
    bonnet_rotation_ = slerp(middle, bonnet_rotation_, decay(dt, *bonnet_smoothing_));
    const double speed = horizontal_speed(t);
    speed_ = std::lerp((previous_speed_ + speed) / 2, speed_, decay(dt, *fov_smoothing_));
    look_x_ = std::lerp(static_cast<double>(t.look_x), look_x_, decay(dt, kLookSmoothing));
    look_y_ = std::lerp(static_cast<double>(t.look_y), look_y_, decay(dt, kLookSmoothing));

    lift_kept = decay(dt, kLiftSmoothing);
    previous_position_ = t.position;
    previous_rotation_ = t.rotation;
    previous_heading_ = heading;
    previous_speed_ = speed;
  }

  const CameraPose chase = chase_pose(t, lift_kept);
  pose_ = view_ == CameraView::chase ? chase : bonnet_pose(t);
  const double s = std::clamp(speed_ / kFovFastSpeed, 0.0, 1.0);
  pose_.fov_deg = static_cast<float>(std::lerp(*fov_slow_, *fov_fast_, s * s * (3 - 2 * s)));
  return pose_;
}

CameraPose Camera::chase_pose(const CameraTarget& t, double lift_kept) {
  const Vec3 lag = Vec3{x_.value, y_.value, z_.value} - t.position;
  const double stretch = *stretch_;
  const Vec3 anchor = t.position + lag / std::sqrt(1 + length_squared(lag) / (stretch * stretch));

  const double fast = std::clamp(speed_ / kFovFastSpeed, 0.0, 1.0);
  const double distance = *distance_ * (1 - *pull_in_ * fast);
  const double yaw = heading_.value - look_x_ * kLookYaw;
  Vec3 position = anchor + Vec3{distance * std::sin(yaw), *height_, distance * std::cos(yaw)};

  if (t.ground_height) {
    const Vec3 halfway = lerp(position, anchor, 0.4);
    const double ground = highest_ground(t, position);
    const double wanted =
        std::max({0.0, ground + *clearance_ - position.y,
                  t.ground_height(halfway.x, halfway.z) + kMinHeight - halfway.y});
    lift_ = std::lerp(wanted, lift_, lift_kept);
    position.y = std::max(position.y + lift_, ground + kMinHeight);
  }

  const double pitch = std::atan2(anchor.y + *look_height_ - position.y, distance) + look_y_ * kLookPitch;
  return {position, yaw_pitch(yaw, pitch)};
}

CameraPose Camera::bonnet_pose(const CameraTarget& t) const {
  Vec3 position = t.position + t.rotation * Vec3{0, *bonnet_up_, -*bonnet_forward_};
  if (t.ground_height) position.y = std::max(position.y, highest_ground(t, position) + kMinHeight);
  return {position, bonnet_rotation_ * yaw_pitch(-look_x_ * kLookYaw, look_y_ * kLookPitch)};
}

}  // namespace dt
