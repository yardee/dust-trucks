#include "test.h"

#include <algorithm>
#include <limits>
#include <numbers>
#include <vector>

#include "base/tuning.h"
#include "base/vec.h"
#include "game/camera.h"
#include "game/input_shaper.h"

using namespace dt;

namespace {

constexpr float kTick = 1.0f / 240;
constexpr double kDegree = std::numbers::pi / 180;

constexpr float kmh(float v) { return v / 3.6f; }

dt_input keys(float throttle, float brake = 0, float steer = 0) {
  dt_input in{};
  in.digital = 1;
  in.throttle = throttle;
  in.brake = brake;
  in.steer = steer;
  return in;
}

DriveInput run(InputShaper& shaper, const dt_input& in, const Motion& speed, float seconds, float dt = kTick) {
  DriveInput out;
  for (int i = 0, n = static_cast<int>(std::lround(seconds / dt)); i < n; ++i) out = shaper.step(in, speed, dt);
  return out;
}

struct Shaper {
  Tuning tuning;
  InputShaper shaper{tuning};
};

struct Rig {
  Tuning tuning;
  Camera camera{tuning};
};

Quat heading(double radians) { return Quat::from_axis_angle({0, 1, 0}, radians); }

CameraTarget standing(Vec3 position = {0, 0.65, 0}) {
  CameraTarget t;
  t.position = position;
  t.ground_height = [](double, double) { return 0.0; };
  return t;
}

double angle_between(const Quat& a, const Quat& b) {
  return 2 * std::acos(std::min(1.0, std::abs(dot(a, b))));
}

}  // namespace

TEST(tap_gives_gentle_throttle) {
  Shaper tap;
  CHECK_NEAR(run(tap.shaper, keys(1), 0, 0.1f).throttle, 0.35, 0.01);
  float peak = 0;
  for (int i = 0; i < 240; ++i) peak = std::max(peak, tap.shaper.step(keys(0), 0, kTick).throttle);
  CHECK_IN_RANGE(peak, 0.0, 0.36);
  CHECK_NEAR(tap.shaper.step(keys(0), 0, kTick).throttle, 0, 0);

  Shaper hold;
  float previous = 0;
  for (int i = 1; i <= 144; ++i) {
    const float now = hold.shaper.step(keys(1), 0, kTick).throttle;
    CHECK(now > previous);
    if (i == 132) CHECK(now < 0.95f);
    previous = now;
  }
  CHECK_NEAR(previous, 1, 0.01);
}

TEST(repeated_taps_hold_partial_throttle) {
  Shaper s;
  float low = 1, high = 0;
  for (int cycle = 0; cycle < 20; ++cycle) {
    for (int i = 0; i < 72; ++i) {
      const float throttle = s.shaper.step(keys(i < 24 ? 1.0f : 0.0f), 0, kTick).throttle;
      if (cycle < 5) continue;
      low = std::min(low, throttle);
      high = std::max(high, throttle);
    }
  }
  CHECK_IN_RANGE(low, 0.10, 0.35);
  CHECK_IN_RANGE(high, 0.30, 0.50);
}

TEST(braking_cuts_throttle_at_once) {
  Shaper s;
  run(s.shaper, keys(1), 20, 1);
  const DriveInput out = s.shaper.step(keys(1, 1), 20, kTick);
  CHECK_NEAR(out.throttle, 0, 0);
  CHECK(out.brake > 0);
  CHECK_NEAR(run(s.shaper, keys(1, 1), 20, 0.3f).brake, 1, 0);
}

TEST(analog_input_passes_unshaped) {
  Shaper s;
  dt_input in{};
  for (const float speed : {0.0f, 45.0f}) {
    in.throttle = 0.37f;
    in.brake = 0.61f;
    in.steer = -0.83f;
    in.handbrake = 0.25f;
    const DriveInput out = s.shaper.step(in, speed, kTick);
    CHECK(out.throttle == in.throttle && out.brake == in.brake);
    CHECK(out.steer == in.steer && out.handbrake == in.handbrake);
    CHECK(!out.reverse);
    in = {};
    CHECK_NEAR(s.shaper.step(in, speed, kTick).steer, 0, 0);
  }
}

TEST(damaged_input_is_made_safe) {
  Shaper s;
  dt_input in{};
  in.throttle = std::numeric_limits<float>::quiet_NaN();
  in.steer = std::numeric_limits<float>::infinity();
  in.brake = 7;
  DriveInput out = s.shaper.step(in, 0, kTick);
  CHECK(out.throttle == 0 && out.steer == 0 && out.brake == 1);
  in.digital = 1;
  run(s.shaper, in, std::numeric_limits<float>::quiet_NaN(), 0.5f);
  out = run(s.shaper, keys(1, 0, 1), 0, 1);
  CHECK(out.throttle == 1 && out.steer == 1);
}

TEST(steering_slows_with_speed) {
  Shaper slow;
  CHECK_IN_RANGE(run(slow.shaper, keys(0, 0, 1), 0, 0.30f).steer, 0.6, 0.95);
  CHECK_NEAR(run(slow.shaper, keys(0, 0, 1), 0, 0.05f).steer, 1, 0.02);

  Shaper fast;
  CHECK_IN_RANGE(run(fast.shaper, keys(0, 0, -1), kmh(120), 0.80f).steer, -0.48, -0.3);
  CHECK_NEAR(run(fast.shaper, keys(0, 0, -1), kmh(120), 0.10f).steer, -0.5, 0.01);
  CHECK_NEAR(run(fast.shaper, keys(0, 0, -1), kmh(170), 2).steer, -0.5, 0.01);

  float previous_lock = 2, previous_start = 2;
  for (float v = 0; v <= 120; v += 10) {
    Shaper s;
    const float start = run(s.shaper, keys(0, 0, 1), kmh(v), 0.1f).steer;
    const float lock = run(s.shaper, keys(0, 0, 1), kmh(v), 2).steer;
    CHECK(start < previous_start && lock < previous_lock);
    previous_start = start;
    previous_lock = lock;
  }
}

TEST(steering_returns_faster_than_it_turns) {
  Shaper s;
  run(s.shaper, keys(0, 0, 1), kmh(80), 2);
  int ticks = 0;
  while (s.shaper.step(keys(0), kmh(80), kTick).steer > 0 && ticks < 1000) ++ticks;
  Shaper turn;
  int turning = 0;
  const float lock = run(s.shaper, keys(0, 0, 1), kmh(80), 2).steer;
  while (turn.shaper.step(keys(0, 0, 1), kmh(80), kTick).steer < lock && turning < 1000) ++turning;
  CHECK(ticks * 1.3 < turning);
  CHECK(turning < 1000);
}

TEST(shaping_independent_of_step_length) {
  const dt_input sequence[] = {keys(1, 0, 1), keys(0, 0, -1), keys(1, 0, 0), keys(0, 1, 1)};
  Shaper fine, coarse;
  for (const dt_input& in : sequence) {
    const DriveInput a = run(fine.shaper, in, 10, 0.2f, 1.0f / 960);
    const DriveInput b = run(coarse.shaper, in, 10, 0.2f, 1.0f / 30);
    CHECK_NEAR(a.throttle, b.throttle, 1e-3);
    CHECK_NEAR(a.brake, b.brake, 1e-3);
    CHECK_NEAR(a.steer, b.steer, 1e-3);
  }
}

TEST(brake_key_backs_up_from_standstill) {
  Shaper s;
  DriveInput out = run(s.shaper, keys(0, 1), 10, 1);
  CHECK(!out.reverse && out.brake == 1 && out.throttle == 0);

  // Whoever brakes to a stop wants to stand, so the truck holds before it backs up.
  out = run(s.shaper, keys(0, 1), 0, 0.5f);
  CHECK(!out.reverse && out.brake == 1 && out.throttle == 0);
  out = run(s.shaper, keys(0, 1), 0, 0.2f);
  CHECK(out.reverse && out.brake == 0);
  CHECK(out.throttle > 0.3f);

  // A new press backs up at once.
  Shaper again;
  run(again.shaper, keys(0, 1), 0, 0.2f);
  run(again.shaper, keys(0, 0), 0, 0.1f);
  out = run(again.shaper, keys(0, 1), 0, 0.1f);
  CHECK(out.reverse && out.brake == 0);

  out = run(s.shaper, keys(1, 0), -5, 0.5f);
  CHECK(out.reverse && out.brake == 1 && out.throttle == 0);

  out = run(s.shaper, keys(1, 0), 0, 0.1f);
  CHECK(!out.reverse && out.brake == 0);
  CHECK_NEAR(out.throttle, 0.35, 0.01);
}

TEST(brake_key_brakes_while_the_truck_moves_in_any_direction) {
  Shaper s;
  run(s.shaper, keys(0, 1), 30, 1);
  for (const Motion& motion : {Motion(0, 15), Motion(-10, 12), Motion(-8, 8)}) {
    const DriveInput out = run(s.shaper, keys(0, 1), motion, 2);
    CHECK(!out.reverse && out.brake == 1 && out.throttle == 0);
  }
  CHECK(!run(s.shaper, keys(0, 1), 0, 0.5f).reverse);
  CHECK(run(s.shaper, keys(0, 1), 0, 0.2f).reverse);

  // Pressed in the middle of a slide.
  Shaper slide;
  CHECK(!run(slide.shaper, keys(0, 1), {0.5f, 15}, 2).reverse);
  // Rolling back already.
  Shaper back;
  CHECK(run(back.shaper, keys(0, 1), -5, 0.1f).reverse);
  // Swinging round while backing up.
  CHECK(run(back.shaper, keys(0, 1), {0, 8}, 1).reverse);
}

TEST(rocking_presses_come_in_gently) {
  Shaper s;
  CHECK_NEAR(run(s.shaper, keys(1), 0, 2).throttle, 1, 0.01);
  // Straight from one key to the other without having got away.
  for (const bool back : {true, false, true}) {
    const DriveInput out = run(s.shaper, back ? keys(0, 1) : keys(1), 0, 1);
    CHECK(out.reverse == back);
    CHECK_IN_RANGE(out.throttle, 0.15, 0.25);
  }
  // It grows as the truck gets going.
  const float slow = run(s.shaper, keys(0, 1), -3, 1).throttle, faster = run(s.shaper, keys(0, 1), -6, 1).throttle;
  CHECK_IN_RANGE(slow, 0.3, 0.45);
  CHECK_IN_RANGE(faster, 0.45, 0.65);
  CHECK_NEAR(run(s.shaper, keys(0, 1), -15, 1).throttle, 1, 0.01);

  // A second press of the same key asks for full power.
  Shaper again;
  run(again.shaper, keys(1), 0, 2);
  run(again.shaper, keys(0, 1), 0, 1);
  run(again.shaper, keys(0), 0, 0.2f);
  CHECK_NEAR(run(again.shaper, keys(0, 1), 0, 0.7f).throttle, 1, 0.01);
}

TEST(backing_out_of_deep_ground_starts_with_a_tap) {
  constexpr float kMud = 0.25f, kSand = 0.16f;
  Shaper mud, sand, forward;
  CHECK_NEAR(run(mud.shaper, keys(0, 1), {0, 0, kMud}, 2).throttle, 0.35, 0.01);
  CHECK_IN_RANGE(run(mud.shaper, keys(0, 1), {-5, 5, kMud}, 1).throttle, 0.5, 0.7);
  CHECK_NEAR(run(sand.shaper, keys(0, 1), {0, 0, kSand}, 2).throttle, 1, 0.01);
  CHECK_NEAR(run(forward.shaper, keys(1), {0, 0, kMud}, 2).throttle, 1, 0.01);

  // Also after braking to a stop with the same key, and when it is pressed once more.
  Shaper braked;
  run(braked.shaper, keys(0, 1), {8, 8, kMud}, 1);
  CHECK_NEAR(run(braked.shaper, keys(0, 1), {0, 0, kMud}, 2).throttle, 0.35, 0.01);
  run(braked.shaper, keys(0), {0, 0, kMud}, 0.5f);
  CHECK_NEAR(run(braked.shaper, keys(0, 1), {0, 0, kMud}, 2).throttle, 0.35, 0.01);
}

TEST(rocking_does_not_wait_at_the_turn) {
  Shaper s;
  run(s.shaper, keys(1), 0, 2);
  run(s.shaper, keys(1), 2, 0.3f);
  run(s.shaper, keys(0, 1), 1.5f, 0.2f);
  CHECK(run(s.shaper, keys(0, 1), 0.5f, 0.05f).reverse);
}

TEST(turning_round_on_firm_ground_keeps_full_power) {
  Shaper s;
  run(s.shaper, keys(1), 0, 0.3f);
  run(s.shaper, keys(1), 6, 1);
  run(s.shaper, keys(0, 1), 3, 0.5f);
  const DriveInput out = run(s.shaper, keys(0, 1), 0, 1.2f);
  CHECK(out.reverse);
  CHECK_NEAR(out.throttle, 1, 0.01);

  // Nor does it matter what happened before the truck was put back on its wheels.
  Shaper stuck;
  run(stuck.shaper, keys(1), 0, 2);
  dt_input reset = keys(0);
  reset.reset = 1;
  stuck.shaper.step(reset, 0, kTick);
  CHECK_NEAR(run(stuck.shaper, keys(0, 1), 0, 0.6f).throttle, 1, 0.01);
}

TEST(only_keys_ask_for_a_measured_brake) {
  Shaper s;
  CHECK(s.shaper.step(keys(0, 1), 20, kTick).measured_brake);
  dt_input pedal{};
  pedal.brake = 1;
  CHECK(!s.shaper.step(pedal, 20, kTick).measured_brake);
}

TEST(buttons_act_once_per_press) {
  Shaper s;
  dt_input in{};
  CHECK(!s.shaper.step(in, 0, kTick).low_range);
  in.low_range = in.diff_lock = in.next_camera = in.reset = 1;
  DriveInput out = s.shaper.step(in, 0, kTick);
  CHECK(out.low_range && out.diff_lock && out.next_camera && out.reset);
  out = run(s.shaper, in, 0, 0.5f);
  CHECK(out.low_range && out.diff_lock && !out.next_camera && !out.reset);
  out = run(s.shaper, dt_input{}, 0, 0.5f);
  CHECK(out.low_range && out.diff_lock);
  out = s.shaper.step(in, 0, kTick);
  CHECK(!out.low_range && !out.diff_lock && out.next_camera && out.reset);

  in = {};
  in.reverse = 1;
  CHECK(s.shaper.step(in, 0, kTick).reverse);
  CHECK(!s.shaper.step(dt_input{}, 0, kTick).reverse);
}

TEST(fov_62_to_78_and_monotonic) {
  Rig rig;
  CameraTarget t = standing();
  float previous = 0, largest_step = 0;
  for (int v = 0; v <= 200; v += 5) {
    t.velocity = {0, 0, -v / 3.6};
    float fov = 0;
    for (int i = 0; i < 960; ++i) fov = rig.camera.step(t, kTick).fov_deg;
    if (v == 0) CHECK_NEAR(fov, 62, 0.01);
    if (v > 0) largest_step = std::max(largest_step, fov - previous);
    if (v > 0 && v <= 170) CHECK(fov > previous);
    if (v >= 170) CHECK_NEAR(fov, 78, 0.05);
    previous = fov;
  }
  CHECK(largest_step < 1.0f);

  t.velocity = {};
  const float before = previous;
  CHECK(before - rig.camera.step(t, kTick).fov_deg < 0.5f);
}

TEST(camera_never_below_ground) {
  const auto hills = [](double x, double z) {
    return 6 * std::sin(x * 0.11) * std::cos(z * 0.13) + 1.5 * std::sin(z * 0.6) +
           (std::fmod(std::abs(z), 9.0) < 0.6 ? 1.2 : 0.0);
  };
  for (const CameraView view : {CameraView::chase, CameraView::bonnet}) {
    Rig rig;
    double lowest = 1e9;
    CameraTarget t;
    t.ground_height = hills;
    for (int i = 0; i < 240 * 20; ++i) {
      const double time = i * kTick;
      const Vec3 position{20 * std::sin(time * 0.4), 0, -25 * time};
      t.position = position + Vec3{0, hills(position.x, position.z) + 0.65, 0};
      t.velocity = {8 * std::cos(time * 0.4), 0, -25};
      t.rotation = heading(-std::sin(time)) * Quat::from_axis_angle({0, 0, 1}, time);
      t.look_x = static_cast<float>(std::sin(time * 0.7));
      t.look_y = static_cast<float>(std::cos(time * 0.9));
      t.next_view = i == 0 && view == CameraView::bonnet;
      const CameraPose pose = rig.camera.step(t, kTick);
      lowest = std::min(lowest, pose.position.y - hills(pose.position.x, pose.position.z));
    }
    CHECK(rig.camera.view() == view);
    CHECK(lowest >= 0.2);
  }
}

namespace {

std::vector<CameraPose> drive(int rate, CameraView view) {
  Rig rig;
  std::vector<CameraPose> samples;
  CameraTarget t = standing();
  for (int i = 0; i <= rate * 6; ++i) {
    const double time = static_cast<double>(i) / rate;
    const double yaw = 0.6 * std::sin(time * 1.3);
    t.position = {6 * std::sin(time * 0.8), 0.65 + 0.15 * std::sin(time * 5), -3 * time * time};
    t.velocity = {4.8 * std::cos(time * 0.8), 0, -6 * time};
    t.rotation = heading(yaw) * Quat::from_axis_angle({1, 0, 0}, 0.05 * std::sin(time * 4));
    t.look_x = time > 3 ? 0.5f : 0.0f;
    t.next_view = i == 0 && view == CameraView::bonnet;
    const CameraPose pose = rig.camera.step(t, 1.0f / rate);
    if (i % (rate / 10) == 0) samples.push_back(pose);
  }
  return samples;
}

}  // namespace

TEST(camera_step_independent_of_frame_rate) {
  for (const CameraView view : {CameraView::chase, CameraView::bonnet}) {
    const std::vector<CameraPose> reference = drive(960, view);
    for (const int rate : {240, 120, 60}) {
      const std::vector<CameraPose> other = drive(rate, view);
      if (!CHECK(other.size() == reference.size())) return;
      double position = 0, angle = 0, fov = 0;
      for (size_t i = 0; i < reference.size(); ++i) {
        const CameraPose &a = reference[i], &b = other[i];
        position = std::max(position, length(a.position - b.position));
        angle = std::max(angle, angle_between(a.rotation, b.rotation) / kDegree);
        fov = std::max(fov, static_cast<double>(std::abs(a.fov_deg - b.fov_deg)));
      }
      CHECK_IN_RANGE(position, 0.0, 0.05);
      CHECK_IN_RANGE(angle, 0.0, 0.5);
      CHECK_IN_RANGE(fov, 0.0, 0.05);
    }
  }
}

TEST(chase_horizon_stays_level) {
  Rig rig;
  CameraTarget t = standing();
  for (int i = 0; i < 240 * 5; ++i) {
    const double time = i * kTick;
    t.rotation = heading(time) * Quat::from_axis_angle({1, 0, 0}, 0.4 * std::sin(3 * time)) *
                 Quat::from_axis_angle({0, 0, 1}, 0.6 * std::sin(5 * time));
    const Vec3 right = rig.camera.step(t, kTick).rotation * Vec3{1, 0, 0};
    CHECK_NEAR(right.y, 0, 1e-9);
  }
}

TEST(chase_sits_behind_and_looks_at_truck) {
  Rig rig;
  for (const double yaw : {0.0, 1.0, 3.1, -3.1, -2.0}) {
    CameraTarget t = standing({100, 0.65, -40});
    t.rotation = heading(yaw);
    CameraPose pose;
    for (int i = 0; i < 240 * 4; ++i) pose = rig.camera.step(t, kTick);
    const Vec3 local = conjugate(t.rotation) * (pose.position - t.position);
    CHECK_NEAR(local.x, 0, 0.02);
    CHECK_IN_RANGE(local.z, 4.5, 7.5);
    CHECK_IN_RANGE(pose.position.y, 1.3, 3.0);
    const Vec3 to_truck = normalized(t.position - pose.position);
    CHECK(dot(pose.rotation * Vec3{0, 0, -1}, to_truck) > std::cos(12 * kDegree));
  }
}

TEST(crash_does_not_push_camera_into_truck) {
  Rig rig;
  CameraTarget t = standing();
  double z = 0, nearest = 1e9, farthest = 0;
  for (int i = 0; i < 240 * 6; ++i) {
    const double speed = i < 480 ? 47 : 0;
    z -= speed * kTick;
    t.position.z = z;
    t.velocity.z = -speed;
    const double distance = rig.camera.step(t, kTick).position.z - z;
    nearest = std::min(nearest, distance);
    farthest = std::max(farthest, distance);
  }
  CHECK(nearest > 3.0);
  CHECK(farthest < 8.0);
}

TEST(cut_moves_camera_at_once) {
  Rig rig, fresh;
  CameraTarget t = standing();
  t.velocity = {0, 0, -40};
  for (int i = 0; i < 240; ++i) rig.camera.step(t, kTick);
  CameraTarget moved = standing({300, 0.65, 50});
  moved.rotation = heading(2);
  moved.cut = true;
  const CameraPose a = rig.camera.step(moved, kTick), b = fresh.camera.step(moved, kTick);
  CHECK_NEAR(length(a.position - b.position), 0, 1e-9);
  CHECK_NEAR(angle_between(a.rotation, b.rotation), 0, 1e-6);
  CHECK_NEAR(a.fov_deg, b.fov_deg, 1e-4);
}

TEST(first_picture_is_already_settled) {
  Rig rig;
  CameraTarget t = standing({0, 0.65, 0});
  t.ground_height = [](double, double z) { return 0.4 * z; };
  const CameraPose first = rig.camera.step(t, kTick);
  CameraPose later;
  for (int i = 0; i < 720; ++i) later = rig.camera.step(t, kTick);
  CHECK_NEAR(length(first.position - later.position), 0, 1e-6);
}

TEST(damaged_target_keeps_last_pose) {
  Rig rig;
  CameraTarget t = standing();
  const CameraPose good = rig.camera.step(t, kTick);
  t.position.x = std::numeric_limits<double>::quiet_NaN();
  CHECK(rig.camera.step(t, kTick).position == good.position);
  CHECK(is_finite(rig.camera.step(standing(), kTick).position));
}
