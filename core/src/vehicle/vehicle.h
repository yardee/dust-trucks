#pragma once

#include <array>
#include <span>
#include <vector>

#include "game/drive_input.h"
#include "vehicle/body.h"
#include "vehicle/drivetrain.h"
#include "vehicle/params.h"

namespace dt {

// Soil that left the field during one chassis step. The caller must put it back.
struct Thrown {
  double kg = 0;
  Vec3 position, velocity;
  float moisture = 0;
  uint8_t material = 0;
};

struct WheelState {
  Vec3 center, velocity;
  Quat rotation;  // with steering and spin; the axle is along +x
  float omega = 0, spin_angle = 0, steer_angle = 0;  // + rolls forward, + steers right
  float compression = 0, compression_speed = 0;      // m from full droop, m/s
  float load = 0;                                    // N, mean of the step
  float suction_released = 0;                        // N, largest of the step
  float moisture = 0, water_depth = 0;
  uint8_t material = 0;
  bool contact = false;
  TireState tire;
  std::array<Thrown, 3> thrown;  // by the tread, splashed to the left and to the right
};

struct VehicleState {
  Body body;
  std::array<WheelState, 4> wheel;  // front left, front right, rear left, rear right
  float forward_speed = 0;          // m/s, negative when rolling back
  float rpm = 0, engine_load = 0;
  int gear = 1;  // -1 in reverse
  bool low_range = false;
  float underbody_load = 0, underbody_depth = 0;  // N, m
  float impact = 0;                               // 0..1, hardest hit on the bump stops or the floor in the step
};

class Vehicle {
 public:
  // Registers the sliders of the truck and its tyres. params.tire.materials must be the table of the soil field.
  Vehicle(const VehicleParams& params, Tuning& tuning);

  // One chassis step of 1/240 s with four wheel substeps. Rocks may be in any order.
  void step(const DriveInput& input, SoilField& soil, std::span<const Rock> rocks, float dt_chassis);
  // Puts the truck on its wheels at rest. `pos` is on the ground under its centre; heading 0 looks along -z and
  // grows to the left.
  void reset(Vec3 pos, float heading);
  // Continues from this pose and motion with the wheels rolling along and the soil forgotten.
  void place(const Body& body);
  const VehicleState& state() const { return state_; }

  // Call between steps after changing sliders.
  void apply_tuning() { params_.apply_tuning(); }
  const VehicleParams& params() const { return params_; }

 private:
  Vec3 hub(int wheel, float compression) const;  // in body axes
  void step_wheels(const DriveInput& input, SoilField& soil, float dt, Vec3& force, Vec3& moment);

  VehicleParams params_;
  VehicleState state_;
  Underbody underbody_;
  Drivetrain drivetrain_;
  std::array<Vec3, 4> mount_;            // wheel centre in body axes at full droop
  std::array<float, 2> rest_{};          // m, compression at rest
  float steer_ = 0;                      // rad
  std::vector<Rock> near_;
};

}  // namespace dt
