#pragma once

namespace dt {

// What the driver's hands and feet do in this step, after shaping. Steer is positive to the right.
struct DriveInput {
  float throttle = 0, brake = 0, steer = 0, handbrake = 0;
  bool low_range = false, diff_lock = false, reverse = false;
  // True for the one step in which the button went down.
  bool next_camera = false, reset = false;
};

}  // namespace dt
