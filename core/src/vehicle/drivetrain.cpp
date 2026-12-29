#include "vehicle/drivetrain.h"

#include <algorithm>
#include <cmath>

namespace dt {

namespace {

constexpr float kPerRpm = static_cast<float>(M_PI / 30);
constexpr float kIdle = 900 * kPerRpm;
constexpr float kClutchTorque = 1300;  // N m
constexpr float kLock = 2e4f;          // N m, holds against anything the tyres can do
constexpr float kLimiterBand = 250 * kPerRpm;

float smooth(float x) {
  x = std::clamp(x, 0.0f, 1.0f);
  return x * x * (3 - 2 * x);
}

}  // namespace

Drivetrain::Drivetrain() : engine_(kIdle) {}

void Drivetrain::start(const DrivetrainParams& params, float wheel_speed) {
  *this = {};
  const int gears = static_cast<int>(params.gears.size());
  while (gear_ < gears && wheel_speed * ratio(params, gear_) > 0.95f * params.limit) ++gear_;
  engine_ = std::max(kIdle, wheel_speed * ratio(params, gear_));
}

float Drivetrain::ratio(const DrivetrainParams& params, int gear) const {
  const float ratio = gear < 0 ? -params.reverse : params.gears[static_cast<size_t>(gear - 1)];
  return ratio * (low_ ? params.low_range : 1);
}

void Drivetrain::shift(const DrivetrainParams& params, const DriveInput& input, float forward_speed, float wheel_radius,
                       float dt) {
  const float wheel_speed = std::abs(forward_speed) / wheel_radius;
  rolling_ = wheel_speed;
  shifting_ = std::max(0.0f, shifting_ - dt);
  settled_ += dt;
  const auto change = [&](int gear) {
    if (gear == gear_) return;
    gear_ = gear;
    shifting_ = params.shift_time;
    settled_ = 0;
  };

  const int gears = static_cast<int>(params.gears.size());
  if (input.low_range != low_) {
    const float after = wheel_speed * params.gears.front() * params.low_range;
    if (!input.low_range || after < 0.7f * params.limit) {
      low_ = input.low_range;
      shifting_ = 2 * params.shift_time;
      settled_ = 0;
    }
  }

  // The gearbox cannot turn the truck around while it is rolling the other way.
  constexpr float kTurnaround = 3;
  const bool rolling_on = input.reverse ? forward_speed > kTurnaround : gear_ < 0 && forward_speed < -kTurnaround;
  declutched_ = rolling_on;
  if (rolling_on) return;
  if (input.reverse) {
    change(-1);
    return;
  }
  if (gear_ < 0) {
    change(1);
    return;
  }

  // Wheelspin alone does not change up: the next gear must also suit the speed over the ground.
  if (shifting_ > 0 || settled_ < 0.35f) return;
  const float up = (3200 + 2900 * input.throttle) * kPerRpm * params.limit / (6500 * kPerRpm);
  const float down = (1500 + 2000 * input.throttle) * kPerRpm * params.limit / (6500 * kPerRpm);
  if (gear_ < gears && engine_ > up && wheel_speed * ratio(params, gear_ + 1) > 1.15f * down) {
    change(gear_ + 1);
  } else if (gear_ > 1 && wheel_speed * ratio(params, gear_) < down && wheel_speed * ratio(params, gear_ - 1) < 0.9f * up) {
    change(gear_ - 1);
  }
}

void Drivetrain::step(const DrivetrainParams& params, const DriveInput& input, float wheel_inertia, Wheels& wheels,
                      float dt) {
  constexpr int kEngine = 4;
  const bool open = shifting_ > 0 || declutched_;
  const float limiter = std::clamp((params.limit - engine_) / kLimiterBand + 0.5f, 0.0f, 1.0f);
  const float throttle = open ? 0.0f : input.throttle * limiter;
  const float drag = 45 + 0.3f * engine_;
  const float idling = std::clamp((kIdle - engine_) * 15, 0.0f, 200.0f);
  // The pedal asks for power, so with little throttle spinning wheels stop gaining speed by themselves.
  const float asked = throttle * params.power / std::max(engine_, kIdle);
  const float driving = std::min(asked, params.engine_torque(engine_)) * params.efficiency;
  const float engine_torque = driving + idling - drag * (1 - throttle);
  load_ = throttle;

  std::array<double, 5> speed, ease;  // ease = change of speed per impulse
  for (size_t i = 0; i < 4; ++i) {
    ease[i] = 1.0 / (wheel_inertia + dt * wheels.ground_damping[i]);
    speed[i] = wheels.omega[i] + dt * wheels.ground_torque[i] * ease[i];
  }
  ease[kEngine] = 1.0 / params.engine_inertia;
  speed[kEngine] = std::max(0.0, engine_ + dt * engine_torque * ease[kEngine]);

  const float gearing = ratio(params, gear_);
  const float front = params.front_share, rear = 1 - front;
  const float shaft = std::abs(static_cast<float>(impulse_[kClutch]) / dt * gearing);
  const bool locked = input.diff_lock && params.lockable;
  const auto slip_torque = [&](float share) { return locked ? kLock : params.preload + params.limited_slip * share * shaft; };
  const float released = 1 - input.handbrake;

  struct Row {
    double wheel[4], engine, most;
  };
  std::array<Row, kLinks> rows{};
  // Eases the brake of a wheel that is about to lock, as a driver's foot would. Almost standing, it may lock.
  const auto grip_left = [&](size_t i) {
    if (!input.measured_brake) return 1.0f;
    const float slip = 1 - std::abs(wheels.omega[i]) / std::max(rolling_, 0.1f);
    return std::lerp(1.0f, std::clamp((0.35f - slip) / 0.2f, 0.0f, 1.0f), smooth((rolling_ - 2) / 4));
  };
  const float clutch = open ? 0 : kClutchTorque * smooth((engine_ - 1000 * kPerRpm) / (2500 * kPerRpm));
  rows[kClutch] = {{-gearing * front / 2, -gearing * front / 2, -gearing * rear / 2, -gearing * rear / 2}, 1, clutch * released};
  rows[kFront] = {{1, -1, 0, 0}, 0, slip_torque(front)};
  rows[kRear] = {{0, 0, 1, -1}, 0, slip_torque(rear)};
  rows[kCenter] = {{0.5, 0.5, -0.5, -0.5}, 0, slip_torque(1) * released};
  for (int i = 0; i < 4; ++i) {
    Row& row = rows[static_cast<size_t>(kBrake + i)];
    row.wheel[i] = 1;
    row.most = input.brake * grip_left(static_cast<size_t>(i)) * params.brake_torque * (i < 2 ? params.brake_front_share : 1 - params.brake_front_share) / 2;
    if (i >= 2) row.most += input.handbrake * params.handbrake_torque / 2;
  }

  const std::array<double, 4> before = {speed[0], speed[1], speed[2], speed[3]};
  const auto apply = [&](const Row& row, double impulse) {
    for (size_t i = 0; i < 4; ++i) speed[i] += row.wheel[i] * impulse * ease[i];
    speed[kEngine] += row.engine * impulse * ease[kEngine];
  };
  std::array<double, kLinks> weight{};
  for (size_t k = 0; k < kLinks; ++k) {
    const Row& row = rows[k];
    double give = row.engine * row.engine * ease[kEngine];
    for (size_t i = 0; i < 4; ++i) give += row.wheel[i] * row.wheel[i] * ease[i];
    weight[k] = 1 / give;
    impulse_[k] = std::clamp(impulse_[k], -row.most * dt, row.most * dt);
    apply(row, impulse_[k]);
  }
  for (int pass = 0; pass < 12; ++pass) {
    for (size_t k = 0; k < kLinks; ++k) {
      const Row& row = rows[k];
      if (row.most <= 0) continue;
      double sliding = row.engine * speed[kEngine];
      for (size_t i = 0; i < 4; ++i) sliding += row.wheel[i] * speed[i];
      const double wanted = std::clamp(impulse_[k] - sliding * weight[k], -row.most * dt, row.most * dt);
      apply(row, wanted - impulse_[k]);
      impulse_[k] = wanted;
    }
  }

  for (size_t i = 0; i < 4; ++i) {
    wheels.torque[i] = static_cast<float>((speed[i] - before[i]) / (ease[i] * dt));
    wheels.omega[i] = static_cast<float>(speed[i]);
  }
  engine_ = static_cast<float>(std::max(0.0, speed[kEngine]));
}

}  // namespace dt
