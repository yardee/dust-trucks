#pragma once

#include <string>
#include <vector>

#include "base/json.h"
#include "base/tuning.h"
#include "tire/tire.h"

namespace dt {

struct SuspensionParams {
  float travel = 0;  // m, compression counts from full droop
  float spring = 0;  // N/m
  float progression = 0;  // share by which the spring is stiffer at full travel
  float bump_damping = 0, rebound_damping = 0;  // N s/m
  float bump_zone = 0, bump_zone_damping = 0;   // m before the end of the travel; growth of the bump damping there
  float bump_stop = 0;        // m before the end of the travel
  float bump_stop_force = 0;  // N at the end of the travel
  float anti_roll[2] = {};    // N/m, front and rear
};

struct DrivetrainParams {
  struct TorquePoint {
    float speed, torque;  // rad/s, N m
  };
  std::vector<TorquePoint> curve;
  float power = 0;  // W, the peak of the curve
  float efficiency = 0;
  float engine_inertia = 0;
  float limit = 0;          // rad/s
  std::vector<float> gears;  // engine speed over wheel speed, first gear first
  float reverse = 0;
  float shift_time = 0;
  float low_range = 0;
  float front_share = 0;  // of the drive torque
  bool lockable = false;
  float limited_slip = 0.2f;   // share of the axle torque that the differentials can lock
  float preload = 120;         // N m
  float brake_torque = 0, brake_front_share = 0, handbrake_torque = 0;  // N m, all wheels together

  float engine_torque(float speed) const;  // at full throttle, before the limiter
};

struct UnderbodyParams {
  float stiffness = 1e6f;  // Pa/m
  float damping = 0.04f;   // s, a body crumples and hardly bounces
  float bearing = 1;       // of the plate test in the material file
  float adhesion = 0.5f;   // of the cohesion
  float friction = 0.5f;   // most that steel can hold
  float viscous = 10;      // 1/m, share of the viscosity
  float sink_damping = 6e4f;  // Pa s/m
  float lift = 0.05f, plough_drag = 0.08f;  // of the dynamic pressure
};

struct VehicleParams {
  float mass = 0;  // kg with wheels
  float width = 0, wheelbase = 0, clearance = 0;
  float center_height = 0;  // m above the ground at rest
  float front_weight = 0;
  Vec3 inertia;  // kg m2 about right, up and forward
  float steer_angle = 0;
  float drag_area = 0;  // m2
  float wheel_inertia = 0;
  SuspensionParams suspension;
  DrivetrainParams drivetrain;
  UnderbodyParams underbody;
  TireParams tire;  // tire.materials must be set before a Vehicle is made

  float sprung_mass() const { return mass - 4 * tire.wheel_mass; }

  // Same scheme as Materials: sliders take effect when apply_tuning is called. Registers the tyre as well.
  void add_tunables(Tuning& tuning);
  void apply_tuning();

 private:
  std::vector<const float*> tuned_;
};

// Throws an error naming the key when a value is missing or outside its range.
VehicleParams load_vehicle(const Json& document);
VehicleParams load_vehicle(const std::string& path);

}  // namespace dt
