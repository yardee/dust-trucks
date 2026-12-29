#pragma once

#include <functional>

#include "base/tuning.h"
#include "base/vec.h"

namespace dt {

enum class CameraView { chase, bonnet };

struct CameraTarget {
  Vec3 position;  // centre of mass
  Quat rotation;
  Vec3 velocity;
  float look_x = 0, look_y = 0;  // -1..1, + = right and up
  bool next_view = false;        // true for one step
  bool cut = false;              // true for one step after the truck was moved, e.g. by a reset
  std::function<double(double x, double z)> ground_height;
};

struct CameraPose {
  Vec3 position;
  Quat rotation;
  float fov_deg = 62;  // vertical
};

class Camera {
 public:
  explicit Camera(Tuning& tuning);

  CameraPose step(const CameraTarget& target, float dt);
  CameraView view() const { return view_; }

 private:
  // Critically damped follower.
  struct Follower {
    double value = 0, rate = 0;
    void step(double from, double to, double stiffness, bool lags_in_steady_motion, double dt);
  };

  void start(const CameraTarget& target);
  CameraPose chase_pose(const CameraTarget& target, double lift_kept);
  CameraPose bonnet_pose(const CameraTarget& target) const;

  const float *distance_, *height_, *look_height_, *pull_in_, *follow_, *turn_;
  const float *bonnet_up_, *bonnet_forward_, *bonnet_smoothing_;
  const float *fov_slow_, *fov_fast_, *fov_smoothing_, *stretch_, *clearance_;

  CameraView view_ = CameraView::chase;
  bool started_ = false;
  Vec3 previous_position_;
  Quat previous_rotation_;
  double previous_heading_ = 0;
  Follower x_, y_, z_, heading_;
  Quat bonnet_rotation_;
  double look_x_ = 0, look_y_ = 0, speed_ = 0, previous_speed_ = 0, lift_ = 0;
  CameraPose pose_;
};

}  // namespace dt
