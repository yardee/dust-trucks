#include "vehicle/vehicle.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace dt {

namespace {

constexpr float kGravity = 9.81f;
constexpr float kAirDensity = 1.2f;
constexpr float kDroopStop = 2e5f;     // N/m, strap that ends the travel downwards
constexpr float kSteeringTime = 0.15f;  // s from straight to full lock
constexpr int kSubsteps = 4;

struct SpringForce {
  float force, stiffness, stop;
};
SpringForce spring(const SuspensionParams& p, float x) {
  if (x < 0) return {kDroopStop * x, kDroopStop, 0};
  const float share = x / p.travel;
  SpringForce f{p.spring * x * (1 + p.progression * share * share), p.spring * (1 + 3 * p.progression * share * share), 0};
  const float into = (x - (p.travel - p.bump_stop)) / p.bump_stop;
  if (into > 0) {
    f.stop = p.bump_stop_force * into * into;
    f.force += f.stop;
    f.stiffness += 2 * p.bump_stop_force * into / p.bump_stop;
  }
  return f;
}

float damping(const SuspensionParams& p, float x, float speed) {
  // Hydraulic stops: near the end of the travel the dampers take the energy, or the truck would bounce off its landing.
  const float zone = std::clamp((x - (p.travel - p.bump_zone)) / p.bump_zone, 0.0f, 1.0f);
  return (speed < 0 ? p.rebound_damping : p.bump_damping) * (1 + p.bump_zone_damping * zone);
}

void gather(Thrown& sum, double kg, const Vec3& position, const Vec3& velocity, const TireResult& from) {
  if (kg <= 0) return;
  const double share = kg / (sum.kg + kg);
  sum.kg += kg;
  sum.position = lerp(sum.position, position, share);
  sum.velocity = lerp(sum.velocity, velocity, share);
  sum.moisture += (from.moisture - sum.moisture) * static_cast<float>(share);
  if (share >= 0.5) sum.material = from.material;
}

}  // namespace

Vehicle::Vehicle(const VehicleParams& params, Tuning& tuning) : params_(params), underbody_(params) {
  if (!params_.tire.materials) throw std::invalid_argument("VehicleParams.tire.materials is not set");
  const TireParams& tire = params_.tire;
  const float track = params_.width - tire.width;
  for (int axle = 0; axle < 2; ++axle) {
    const float share = axle == 0 ? params_.front_weight : 1 - params_.front_weight;
    const float load = share * params_.mass * kGravity / 2;
    const float carried = load - tire.wheel_mass * kGravity;
    float low = 0, high = params_.suspension.travel;
    for (int i = 0; i < 40; ++i) {
      const float middle = (low + high) / 2;
      (spring(params_.suspension, middle).force < carried ? low : high) = middle;
    }
    const float rest = rest_[static_cast<size_t>(axle)] = low;
    const float flattened = std::pow(load / (tire.pressure * tire.carcass * tire.width * std::sqrt(2 * tire.radius) * 4 / 3), 2.0f / 3);
    const double z = axle == 0 ? -(1 - params_.front_weight) * params_.wheelbase : params_.front_weight * params_.wheelbase;
    for (int side = 0; side < 2; ++side) {
      mount_[static_cast<size_t>(2 * axle + side)] = {(side ? 0.5 : -0.5) * track,
                                                      tire.radius - flattened - params_.center_height - rest, z};
    }
  }
  params_.add_tunables(tuning);
  reset({}, 0);
}

Vec3 Vehicle::hub(int wheel, float compression) const {
  Vec3 at = mount_[static_cast<size_t>(wheel)];
  at.y += compression;
  return at;
}

void Vehicle::reset(Vec3 pos, float heading) {
  place({pos + Vec3{0, params_.center_height, 0}, {}, Quat::from_axis_angle({0, 1, 0}, heading), {}});
}

void Vehicle::place(const Body& body) {
  state_ = {};
  state_.body = body;
  steer_ = 0;
  underbody_.clear();
  state_.forward_speed = static_cast<float>(dot(body.velocity, body.rotation * Vec3{0, 0, -1}));
  for (int i = 0; i < 4; ++i) {
    WheelState& w = state_.wheel[static_cast<size_t>(i)];
    w.compression = rest_[static_cast<size_t>(i / 2)];
    w.center = body.to_world(hub(i, w.compression));
    w.velocity = body.velocity_at(w.center);
    w.rotation = body.rotation;
    w.omega = state_.forward_speed / params_.tire.radius;
  }
  drivetrain_.start(params_.drivetrain, std::max(0.0f, state_.wheel[0].omega));
  state_.gear = drivetrain_.gear();
  state_.rpm = drivetrain_.engine_speed() * static_cast<float>(30 / M_PI);
}

void Vehicle::step_wheels(const DriveInput& input, SoilField& soil, float dt, Vec3& force, Vec3& moment) {
  const TireParams& tire = params_.tire;
  const SuspensionParams& suspension = params_.suspension;
  Body& body = state_.body;
  body.move(dt);
  const Vec3 up = body.rotation * Vec3{0, 1, 0};

  Drivetrain::Wheels turning;
  std::array<Vec3, 4> axle;
  std::array<float, 4> compression;
  for (size_t i = 0; i < 4; ++i) compression[i] = state_.wheel[i].compression;
  for (size_t i = 0; i < 4; ++i) {
    WheelState& w = state_.wheel[i];
    w.compression += w.compression_speed * dt;
    const Vec3 before = w.center;
    w.center = body.to_world(hub(static_cast<int>(i), w.compression));
    w.velocity = (w.center - before) / static_cast<double>(dt);
    const Quat steered = body.rotation * Quat::from_axis_angle({0, 1, 0}, -w.steer_angle);
    axle[i] = steered * Vec3{1, 0, 0};

    const TireResult r = step_tire(tire, w.tire, {w.center, before, w.velocity, steered, w.omega}, soil, near_, dt);
    turning.omega[i] = w.omega;
    turning.ground_torque[i] = r.spin_torque;
    turning.ground_damping[i] = r.spin_damping;

    const double along = dot(r.force, up);
    const SpringForce s = spring(suspension, w.compression);
    const float bar = suspension.anti_roll[i / 2] * (compression[i] - compression[i ^ 1]);
    const float c = damping(suspension, w.compression, w.compression_speed) + dt * s.stiffness;
    const float driven = static_cast<float>(along - tire.wheel_mass * kGravity * up.y) - s.force - bar;
    w.compression_speed = (tire.wheel_mass * w.compression_speed + dt * driven) / (tire.wheel_mass + dt * c);
    const float strut = s.force + bar + c * w.compression_speed;

    const Vec3 on_body = r.force + up * (strut - along);
    force += on_body;
    moment += cross(w.center - body.position, on_body) + r.moment;

    w.load += r.load / kSubsteps;
    w.suction_released = std::max(w.suction_released, r.suction_released);
    w.contact = w.contact || r.load > 0;
    if (r.load > 0) {
      w.material = r.material;
      w.moisture = r.moisture;
    }
    gather(w.thrown[0], r.removed_kg, r.throw_position, r.throw_velocity, r);
    gather(w.thrown[1], r.splash[0].kg, r.splash[0].position, r.splash[0].velocity, r);
    gather(w.thrown[2], r.splash[1].kg, r.splash[1].position, r.splash[1].velocity, r);
    state_.impact = std::max(state_.impact, std::min(1.0f, s.stop / suspension.bump_stop_force));
  }

  drivetrain_.step(params_.drivetrain, input, params_.wheel_inertia, turning, dt);
  for (size_t i = 0; i < 4; ++i) {
    WheelState& w = state_.wheel[i];
    w.omega = turning.omega[i];
    w.spin_angle = std::remainder(w.spin_angle + w.omega * dt, static_cast<float>(2 * M_PI));
    moment += axle[i] * static_cast<double>(turning.torque[i]);
  }
}

void Vehicle::step(const DriveInput& input, SoilField& soil, std::span<const Rock> rocks, float dt_chassis) {
  Body& body = state_.body;
  const Vec3 forward = body.rotation * Vec3{0, 0, -1};
  state_.forward_speed = static_cast<float>(dot(body.velocity, forward));

  near_.clear();
  const double around = params_.wheelbase + params_.tire.radius + length(body.velocity) * dt_chassis;
  for (const Rock& rock : rocks) {
    const double reach = around + std::max({rock.radii.x, rock.radii.y, rock.radii.z});
    if (length_squared(rock.pos - body.position) < reach * reach) near_.push_back(rock);
  }

  const float most = params_.steer_angle * dt_chassis / kSteeringTime;
  steer_ += std::clamp(input.steer * params_.steer_angle - steer_, -most, most);
  // The inner wheel follows the tighter circle, half as much as pure rolling would ask for.
  const float bend = std::tan(steer_) / params_.wheelbase, side = (params_.width - params_.tire.width) / 4;
  state_.wheel[0].steer_angle = std::atan(params_.wheelbase * bend / (1 + bend * side));
  state_.wheel[1].steer_angle = std::atan(params_.wheelbase * bend / (1 - bend * side));

  drivetrain_.shift(params_.drivetrain, input, state_.forward_speed, params_.tire.radius, dt_chassis);

  state_.impact = 0;
  for (WheelState& w : state_.wheel) {
    w.load = w.suction_released = 0;
    w.contact = false;
    w.thrown = {};
  }
  Vec3 force, moment;
  for (int i = 0; i < kSubsteps; ++i) step_wheels(input, soil, dt_chassis / kSubsteps, force, moment);
  force /= kSubsteps;
  moment /= kSubsteps;

  std::array<float, 4> drop;
  for (size_t i = 0; i < 4; ++i) drop[i] = rest_[i / 2] - state_.wheel[i].compression;
  const UnderbodyLoad floor = underbody_.step(params_, body, drop, soil, near_, dt_chassis);
  force += floor.force;
  moment += floor.moment;
  state_.underbody_load = floor.carried;
  state_.underbody_depth = floor.depth;
  state_.impact = std::min(1.0f, std::max(state_.impact, floor.strike / 6e4f));

  force -= body.velocity * (0.5 * kAirDensity * params_.drag_area * length(body.velocity));

  std::array<Vec3, 4> carried;
  for (size_t i = 0; i < 4; ++i) carried[i] = body.velocity_at(state_.wheel[i].center);
  const Vec3 up = body.rotation * Vec3{0, 1, 0};
  body.push(force, moment, params_, dt_chassis);
  body.velocity.y -= kGravity * dt_chassis;
  for (size_t i = 0; i < 4; ++i) {
    WheelState& w = state_.wheel[i];
    w.compression_speed -= static_cast<float>(dot(body.velocity_at(w.center) - carried[i], up));
    w.rotation = body.rotation * Quat::from_axis_angle({0, 1, 0}, -w.steer_angle) *
                 Quat::from_axis_angle({1, 0, 0}, -w.spin_angle);
    w.water_depth = soil.peek(SoilField::cell_index(static_cast<float>(w.center.x)),
                              SoilField::cell_index(static_cast<float>(w.center.z))).water;
  }

  state_.rpm = drivetrain_.engine_speed() * static_cast<float>(30 / M_PI);
  state_.engine_load = drivetrain_.load();
  state_.gear = drivetrain_.gear();
  state_.low_range = drivetrain_.low_range();
}

}  // namespace dt
