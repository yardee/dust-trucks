#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

#include "base/tuning.h"
#include "base/vec.h"
#include "soil/materials.h"
#include "soil/soil_field.h"
#include "tire/rock.h"

namespace dt {

struct TireParams {
  const Materials* materials = nullptr;  // must be the table the soil field uses

  float radius = 0.46f, width = 0.32f;
  float wheel_mass = 65;  // limits the stiffness to what a 960 Hz step can integrate

  float pressure = 1.5e5f;  // Pa
  float carcass = 27;       // 1/m, contact pressure per metre of deflection relative to the inflation
  float damping = 0.004f;   // s
  float rolling_resistance = 0.015f;
  float base_friction = 0.65f, rock_friction = 0.75f;

  float lug_height = 0.018f, void_share = 0.35f;
  float lug_grip = 1.3f;        // of the cohesion, held between the lugs
  float wet_grip = 2.2f;        // added in soil that closes around the lugs and the sides
  float cohesion_share = 0.5f;  // of the pressure on the soil, the most that cohesion can add

  float bearing = 1.1f;       // strength under a tyre relative to the plate test in the material file
  float fresh_strength = 3.2f;// extra strength of soil that had no time to give way
  float settle_time = 0.05f;    // s
  float sink_damping = 6000;  // Pa s/m
  float sink_viscosity = 25;  // 1/m, share of the material's viscosity
  float slip_sinkage = 0;     // loss of strength per m/s of slip
  float churn_speed = 0;      // m/s over the ground at which that loss is complete, 0 = always

  float lift = 0.08f, plough_drag = 0.09f;  // of the dynamic pressure
  float plough_speed = 35;                  // m/s, above it the ploughing drag levels off
  float bow_share = 0.3f, splash_share = 0.12f;

  float dig_efficiency = 1.25f;
  float dig_cohesion = 4000;  // Pa, halves the digging rate
  float dig_threshold = 1;    // m/s
  float tread_stick = 0.5f;   // fill per turn
  float tread_clear = 4;      // 1/s
  float packed_loss = 0.6f;

  float wall_grip = 1;
  float wall_speed = 3;          // m/s sideways, above it the push of the soil beside the tyre levels off
  float suction = 2;             // times cohesion
  float suction_time = 2;        // s
  float suction_release = 0.05f;  // m

  // Same scheme as Materials: sliders take effect when apply_tuning is called. Register once per truck.
  void add_tunables(Tuning& tuning);
  void apply_tuning();

  double tread_capacity_kg() const;

 private:
  std::vector<const float*> tuned_;
};

constexpr float kShearDamping = 0.01f;  // s, of a tread

// Friction that follows the distance slid, so it needs no slip ratio and holds at a standstill.
struct Hold {
  Vec3 direction;    // of the force on the sliding part
  float mobilised;   // 0..1 of the full grip
  float stiffening;  // 1/m, how fast the mobilised share still grows with the distance
};
// `shear` is kept between the steps and must be cleared when the contact is lost. A turning tread carries its
// displacement out of the contact; other parts have a tread speed of 0.
inline Hold hold_against(Vec3& shear, const Vec3& slide, float shear_k, float tread_speed, float contact_length,
                         float dt, float damping = kShearDamping) {
  Vec3 moved = slide * static_cast<double>(dt);
  const double before = length(shear), back = -dot(shear, moved) / (before + 1e-12);
  if (back > 0) {
    // Little of the way slid springs back: the grip falls as steeply as it rose at first, however far that was.
    const double held = 1 - std::exp(-before / shear_k);
    const double released = std::min(back / shear_k, held);
    const Vec3 direction = shear / (before + 1e-12);
    shear = direction * (-shear_k * std::log(1 - held + released));
    moved += direction * (released * shear_k);
  }
  shear = (shear + moved) / (1 + dt * std::abs(tread_speed) / contact_length);
  const double longest = 4 * shear_k;
  if (length(shear) > longest) shear *= longest / length(shear);
  const Vec3 loaded = shear + slide * static_cast<double>(damping);
  const float distance = static_cast<float>(length(loaded));
  const float left = std::exp(-distance / shear_k);
  return {loaded * (-1.0 / (distance + 1e-9)), 1 - left, left / shear_k};
}

struct TireState {
  float tread_fill = 0;    // 0..1
  float suction = 0;       // N, force needed to break free
  float contact_time = 0;  // s, how long the soil under the tyre has been loaded
  Vec3 shear;              // m, displacement of the tread against the ground
  Vec3 rock_shear;         // m, the same against the rocks, in the plane of the contact
  std::array<Vec3, 24> edge_shear;  // m, the same for the edges of a wheel lying on its side
  float sinkage = 0;       // m below the surrounding ground
  float slip_speed = 0;    // m/s
  Vec3 pull;               // m, movement since the suction formed
};

struct WheelMotion {
  Vec3 center, prev_center, velocity;
  Quat rot;     // axle along +x; whether it includes the spin does not matter
  float omega;  // rad/s, positive rolls towards -z of the wheel
};

struct Splash {
  double kg = 0;
  Vec3 position, velocity;
};

struct TireResult {
  Vec3 force;             // N on the wheel, world axes
  Vec3 moment;            // N m about the wheel centre, without the part about the axle
  float spin_torque = 0;  // N m from the ground, in the direction of omega
  // Soil that left the field and must be put back by the caller: thrown by the tread and pushed aside.
  double removed_kg = 0;
  Vec3 throw_velocity, throw_position;
  Splash splash[2];

  float spin_damping = 0;  // N m s, how fast the torque falls with omega; see advance_spin
  float load = 0;          // N
  float suction_released = 0;  // N, only in the step in which the soil lets go
  float moisture = 0;
  uint8_t material = 0;
};

// Call at 960 Hz. Changes the soil under the wheel. Soil taken from the field equals removed_kg, the
// splashes and the growth of tread_mass.
TireResult step_tire(const TireParams& params, TireState& state, const WheelMotion& motion, SoilField& soil,
                     std::span<const Rock> rocks, float dt);

inline double tread_mass(const TireParams& params, const TireState& state) {
  return state.tread_fill * params.tread_capacity_kg();
}

// Stays stable at any grip. `torque` is the sum of the drive, brake and ground torques.
inline float advance_spin(float omega, float torque, float spin_damping, float inertia, float dt) {
  return omega + dt * torque / (inertia + dt * spin_damping);
}

}  // namespace dt
