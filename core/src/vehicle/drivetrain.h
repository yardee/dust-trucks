#pragma once

#include <array>

#include "game/drive_input.h"
#include "vehicle/params.h"

namespace dt {

// Engine, automatic clutch and gearbox, three differentials and the brakes. Clutches, locks and brakes are
// solved together as dry friction, so a locked wheel stands still and nothing chatters.
class Drivetrain {
 public:
  Drivetrain();

  // Engaged in the gear that suits wheels already turning at this speed.
  void start(const DrivetrainParams& params, float wheel_speed);

  // Chooses the gear; once per chassis step. `forward_speed` is that of the truck over the ground.
  void shift(const DrivetrainParams& params, const DriveInput& input, float forward_speed, float wheel_radius, float dt);

  struct Wheels {
    std::array<float, 4> omega{};         // changed by the step
    std::array<float, 4> ground_torque{};  // from the tyres
    std::array<float, 4> ground_damping{};
    std::array<float, 4> torque{};  // result: from the shafts and brakes, reacts on the body
  };
  void step(const DrivetrainParams& params, const DriveInput& input, float wheel_inertia, Wheels& wheels, float dt);

  int gear() const { return gear_; }  // -1 in reverse
  bool low_range() const { return low_; }
  float engine_speed() const { return engine_; }  // rad/s
  float load() const { return load_; }            // 0..1

 private:
  float ratio(const DrivetrainParams& params, int gear) const;

  enum Link { kClutch, kFront, kRear, kCenter, kBrake, kLinks = kBrake + 4 };
  std::array<double, kLinks> impulse_{};
  float engine_;
  float load_ = 0;
  float rolling_ = 0;  // rad/s of a wheel that does not slip
  int gear_ = 1;
  bool low_ = false;
  float shifting_ = 0;  // s left with the clutch open
  float settled_ = 0;   // s since the last shift
  bool declutched_ = false;
};

}  // namespace dt
