#pragma once

#include "base/tuning.h"
#include "dt/dt_api.h"
#include "game/drive_input.h"

namespace dt {

struct Motion {
  float forward = 0;      // m/s, negative when rolling backwards
  float over_ground = 0;  // m/s, in any direction
  float sunk = 0;         // m, how deep the wheels stand in the ground

  Motion(float straight) : Motion(straight, straight < 0 ? -straight : straight) {}
  Motion(float forward, float over_ground, float sunk = 0) : forward(forward), over_ground(over_ground), sunk(sunk) {}
};

// Turns on/off keys into gradual pedals and steering. Analog values pass through unchanged.
//
// low_range and diff_lock toggle on each press; reverse is selected while its button is held.
// On the keyboard the brake key also backs up once the truck stands, and the throttle key then brakes. A truck that
// slides sideways or has spun round does not stand yet.
//
// Full throttle digs a stuck truck in, and a key has no half way. Whoever changes direction after trying in vain to
// get away is rocking the truck free: that press comes in gently and grows as the truck gets going. Releasing the key
// and pressing it again gives full power. Backing out of deep ground also starts with no more than a tap gives, which
// frees a truck that has only stopped there but not one that has dug itself in.
class InputShaper {
 public:
  explicit InputShaper(Tuning& tuning);

  DriveInput step(const dt_input& input, const Motion& motion, float dt);

 private:
  void shape_keys(const dt_input& input, const Motion& motion, float dt);

  const float *tap_level_, *tap_time_, *full_time_, *release_time_, *drop_time_, *brake_time_;
  const float *rocking_level_, *rocking_end_speed_;
  const float *steer_time_slow_, *steer_time_fast_, *steer_lock_fast_, *steer_return_;

  float throttle_ = 0, brake_ = 0, steer_ = 0;
  bool backing_ = false, going_ = false;
  float start_level_ = 1;  // most throttle this press gives until the truck gets going
  float tried_ = 0;  // s of driving since the truck last got away
  bool braking_ = false;  // the brake key has been down since the truck was moving
  float stopped_ = 0;     // s it has been held since the truck came to a stop
  bool low_range_ = false, diff_lock_ = false;
  bool low_range_held_ = false, diff_lock_held_ = false, camera_held_ = false, reset_held_ = false;
};

}  // namespace dt
