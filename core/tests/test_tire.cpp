#include "test.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "soil/materials.h"
#include "soil/soil_field.h"
#include "tire/tire.h"

using namespace dt;

namespace {

enum : uint8_t { kSand, kWetMud, kFirmMud, kGravel };
constexpr const char* kNames[] = {"sand", "wet_mud", "firm_mud", "gravel"};
constexpr float kDt = 1.0f / 960;
constexpr double kLoad = 2000 * 9.81 / 4;
constexpr float kInertia = 9;

struct Ground : TerrainSource {
  uint8_t kind = kWetMud;
  float depth = 0.5f;
  float slope = 0;  // rise towards -z

  Ground(uint8_t kind, float depth, float slope = 0) : kind(kind), depth(depth), slope(slope) {}
  float height(float, float z) const override { return -slope * z; }
  uint8_t material(float, float) const override { return kind; }
  float loose_depth(float, float) const override { return depth; }
  float moisture(float, float) const override {
    constexpr float kMoisture[] = {0.08f, 0.35f, 0.18f, 0.06f};
    return kMoisture[kind];
  }
};

float usual_depth(uint8_t kind) { return kind == kGravel ? 0.03f : 0.5f; }

// One wheel carrying a quarter of the truck. The axle is held level and damped as by a suspension.
struct Rig {
  enum class Drive { kFree, kSpin, kLocked };

  Ground ground;
  Materials materials = load_materials(DT_DATA_DIR "/materials.json");
  Tuning tuning;
  TireParams params;
  SoilField soil;
  TireState state;
  TireResult result;
  std::vector<Rock> rocks;

  Vec3 center, velocity;
  double yaw = 0;
  float omega = 0;
  Drive drive = Drive::kFree;
  float torque = 0;
  bool towed = true;       // horizontal velocity is given; otherwise the ground moves 500 kg
  bool vertical = true;
  double load = kLoad;
  uint64_t steps = 0;
  double thrown = 0;

  explicit Rig(const Ground& g) : ground(g), soil(materials, ground, tuning) {
    params.materials = &materials;
    soil.set_thread_count(1);
    center.y = params.radius;
  }
  Vec3 forward() const { return {-std::sin(yaw), 0, -std::cos(yaw)}; }
  Vec3 right() const { return {std::cos(yaw), 0, -std::sin(yaw)}; }

  void go(double kmh) {
    velocity = forward() * (kmh / 3.6);
    omega = static_cast<float>(kmh / 3.6 / params.radius);
  }
  void step() {
    const Vec3 previous = center;
    center += velocity * static_cast<double>(kDt);
    const WheelMotion motion{center, previous, velocity, Quat::from_axis_angle({0, 1, 0}, yaw), omega};
    result = step_tire(params, state, motion, soil, rocks, kDt);
    thrown += result.removed_kg + result.splash[0].kg + result.splash[1].kg;
    if (vertical) {
      constexpr double kMass = 65, kSuspension = 2500;
      velocity.y += kDt * (result.force.y - load) / kMass;
      velocity.y /= 1 + kDt * kSuspension / kMass;
    }
    if (!towed) {
      velocity.x += kDt * result.force.x / 500;
      velocity.z += kDt * result.force.z / 500;
    }
    if (drive == Drive::kFree) omega = advance_spin(omega, torque + result.spin_torque, result.spin_damping, kInertia, kDt);
    if (++steps % 16 == 0) soil.relax(1.0 / 60, center);
  }
  void run(double seconds) {
    for (int i = 0, n = static_cast<int>(std::lround(seconds / kDt)); i < n; ++i) step();
  }
  template <class F>
  void run(double seconds, F&& each) {
    for (int i = 0, n = static_cast<int>(std::lround(seconds / kDt)); i < n; ++i) {
      step();
      each();
    }
  }
  double net_mass() const { return soil.total_mass() - soil.original_mass(); }
};

struct Towed {
  double drag, sinkage, side, load, ripple;
};

// Averages after the wheel has settled.
Towed tow(uint8_t kind, double kmh) {
  Rig rig(Ground(kind, usual_depth(kind)));
  rig.go(kmh);
  const double v = kmh / 3.6;
  rig.run(std::max(1.0, 3 / v));
  Towed t{};
  int n = 0;
  double squares = 0;
  rig.run(std::max(0.5, 2 / v), [&] {
    t.drag -= dot(rig.result.force, rig.forward());
    t.sinkage += rig.state.sinkage;
    t.load += rig.result.force.y;
    squares += rig.result.force.y * rig.result.force.y;
    ++n;
  });
  t.drag /= n;
  t.sinkage /= n;
  t.load /= n;
  t.ripple = std::sqrt(std::max(0.0, squares / n - t.load * t.load)) / t.load;
  return t;
}

// Depth of the hole after spinning on the spot at a fixed slip.
double dig(uint8_t kind, double seconds, double slip, Rig* keep = nullptr) {
  auto own = std::make_unique<Rig>(Ground(kind, 0.5f));
  Rig& rig = keep ? *keep : *own;
  rig.drive = Rig::Drive::kSpin;
  rig.run(1);
  const double before = rig.center.y;
  rig.omega = static_cast<float>(slip / rig.params.radius);
  rig.run(seconds);
  return before - rig.center.y;
}

}  // namespace

TEST(drag_curve_shape) {
  const double at5 = tow(kWetMud, 5).drag, at20 = tow(kWetMud, 20).drag, at40 = tow(kWetMud, 40).drag;
  const double at80 = tow(kWetMud, 80).drag, at120 = tow(kWetMud, 120).drag;
  std::printf("  drag %.0f %.0f %.0f %.0f %.0f N\n", at5, at20, at40, at80, at120);
  CHECK(at40 > 0);
  CHECK(at40 < at20 && at40 < at80 && at40 < at120);
  CHECK(at5 >= 1.5 * at40);
  CHECK(at80 > at40 && at80 < at5);
}

TEST(floats_when_fast_and_wades_when_slow) {
  for (uint8_t kind : {kWetMud, kSand}) {
    const Towed slow = tow(kind, 5), fast = tow(kind, 120);
    CHECK(fast.sinkage < 0.8 * slow.sinkage);
    CHECK_NEAR(slow.load, kLoad, 0.02 * kLoad);
    CHECK_NEAR(fast.load, kLoad, 0.02 * kLoad);
  }
}

TEST(slow_wading_is_heavy_but_even) {
  for (const double kmh : {5.0, -5.0}) {
    Rig rig(Ground(kWetMud, 0.5f));
    rig.go(kmh);
    rig.run(3);
    double sum = 0, peak = 0;
    int n = 0;
    rig.run(3, [&] {
      const double drag = std::copysign(1.0, kmh) * rig.result.force.z;
      sum += drag;
      peak = std::max(peak, drag);
      ++n;
    });
    CHECK_IN_RANGE(sum / n, 0.35 * kLoad, 0.65 * kLoad);
    CHECK(peak < 1.3 * sum / n);
  }
}

TEST(sinks_when_standing_but_stays_escapable) {
  Rig rig(Ground(kWetMud, 0.5f));
  rig.drive = Rig::Drive::kLocked;
  rig.run(1);
  const double early = rig.state.sinkage;
  rig.run(29);
  const double late = rig.state.sinkage;
  rig.run(30);
  std::printf("  sinkage %.1f cm after 1 s, %.1f after 30 s, %.1f after 60 s\n", early * 100, late * 100,
              rig.state.sinkage * 100);
  CHECK_IN_RANGE(rig.state.sinkage, 0.08, 0.28);
  CHECK_NEAR(rig.state.sinkage, late, 0.01);

  rig.towed = false;
  rig.drive = Rig::Drive::kSpin;
  const Vec3 start = rig.center;
  rig.run(6, [&] {
    const double v = dot(rig.velocity, rig.forward());
    rig.omega = static_cast<float>((std::max(v, 0.0) + 0.5) / rig.params.radius);
  });
  const double moved = dot(rig.center - start, rig.forward());
  std::printf("  moved %.2f m with gentle slip\n", moved);
  CHECK(moved > 1);
}

TEST(spinning_digs_target_depth) {
  const double sand = dig(kSand, 3, 8), wet = dig(kWetMud, 3, 8), firm = dig(kFirmMud, 3, 8);
  std::printf("  dug %.1f cm sand, %.1f wet mud, %.1f firm mud\n", sand * 100, wet * 100, firm * 100);
  CHECK_IN_RANGE(sand, 0.08, 0.25);
  CHECK_IN_RANGE(wet, 0.12, 0.35);
  CHECK_IN_RANGE(firm, 0.02, 0.10);
  CHECK(dig(kSand, 3, 1) < 0.4 * sand);
  CHECK(dig(kWetMud, 3, 1) < 0.5 * wet);
}

TEST(one_minute_of_spin_never_passes_firm_base) {
  for (uint8_t kind : {kSand, kWetMud, kFirmMud}) {
    Rig rig(Ground(kind, 0.5f));
    rig.drive = Rig::Drive::kSpin;
    rig.omega = 40;
    double lowest = 1e9, heaviest = 0;
    rig.run(60, [&] {
      lowest = std::min(lowest, rig.center.y - rig.params.radius);
      heaviest = std::max(heaviest, length(rig.result.force));
    });
    std::printf("  %s: lowest point %.1f cm, largest force %.0f N\n", kNames[kind], lowest * 100, heaviest);
    CHECK(lowest > -0.55);
    CHECK(lowest < -0.3);
    CHECK(is_finite(rig.center) && is_finite(rig.result.force));
    CHECK(heaviest < 5 * kLoad);
  }
}

TEST(lift_gives_no_grip) {
  const auto held_at_depth = [](float lift) {
    Rig rig(Ground(kSand, 0.5f));
    rig.params.lift = lift;
    rig.params.plough_drag = 0;
    rig.vertical = false;
    rig.drive = Rig::Drive::kSpin;
    rig.center.y = rig.params.radius - 0.08;
    rig.go(80);
    rig.omega *= 1.3f;
    rig.run(0.5);
    std::array<double, 3> sum{};
    rig.run(0.25, [&] {
      sum[0] += rig.result.force.y;
      sum[1] -= rig.result.spin_torque / rig.params.radius;
      sum[2] += rig.result.force.z;
    });
    return sum;
  };
  const auto without = held_at_depth(0), with = held_at_depth(0.3f);
  std::printf("  load x%.2f, grip x%.2f\n", with[0] / without[0], with[1] / without[1]);
  CHECK(with[0] > 1.1 * without[0]);
  CHECK(with[1] < 1.03 * without[1]);
  CHECK(with[2] > without[2]);
}

TEST(pull_is_limited_by_soil_strength) {
  // Steady pull at 1.4 m/s of slip on fresh ground, then after half a minute of full wheelspin.
  const auto pull = [](uint8_t kind, double load, bool dug) {
    Rig rig(Ground(kind, usual_depth(kind)));
    rig.load = load;
    rig.drive = Rig::Drive::kSpin;
    rig.run(1);
    if (dug) {
      rig.omega = 87;
      rig.run(30);
    }
    rig.omega = 3;
    rig.run(dug ? 1 : 0.3);
    double sum = 0;
    rig.run(0.25, [&] { sum -= rig.result.force.z / 240; });
    return sum / load;
  };
  for (uint8_t kind : {kSand, kWetMud, kFirmMud, kGravel}) {
    const double light = pull(kind, 500, false), normal = pull(kind, kLoad, false);
    const double bottom = kind == kGravel ? normal : pull(kind, kLoad, true);
    std::printf("  %-9s pull/load %.2f at 500 N, %.2f at %.0f N, %.2f on the base of the hole\n", kNames[kind], light, normal,
                kLoad, bottom);
    CHECK(light < 1);
    CHECK(bottom < 1.05 * normal);
  }
  CHECK(pull(kFirmMud, kLoad, false) < pull(kGravel, kLoad, false));
}

TEST(full_power_does_not_leave_a_deep_hole_in_firm_mud) {
  Rig rig(Ground(kFirmMud, 0.5f));
  rig.drive = Rig::Drive::kSpin;
  rig.omega = 87;
  rig.run(25);
  CHECK(rig.center.y - rig.params.radius < -0.4);
  rig.towed = false;
  rig.drive = Rig::Drive::kFree;
  rig.omega = 0;
  const Vec3 start = rig.center;
  double farthest = 0;
  rig.run(3, [&] {
    rig.torque = rig.omega < 87 ? 3000.0f : 0.0f;
    farthest = std::max(farthest, dot(rig.center - start, rig.forward()));
  });
  std::printf("  moved %.2f m\n", farthest);
  CHECK(farthest < 0.5);
}

TEST(rut_wall_pushes_sideways) {
  const auto side_force = [](bool rut, double yaw) {
    Rig rig(Ground(kFirmMud, 0.5f));
    if (rut) {
      for (int z = -140; z <= 20; ++z) {
        for (int x = -3; x <= 3; ++x) rig.soil.wake(x, z).loose -= 0.2f;
      }
      rig.center.y -= 0.2;
    }
    rig.yaw = yaw;
    rig.velocity = {0, 0, -3};
    rig.omega = 3 / rig.params.radius;
    double sum = 0;
    int n = 0;
    rig.run(0.5);
    rig.run(1, [&] {
      sum += rig.result.force.x;
      ++n;
    });
    return sum / n;
  };
  // Turned left, the wheel slides to its right and the ground pushes it to the left.
  const double turn = 5 * M_PI / 180;
  const double flat = side_force(false, turn), left = side_force(true, turn), right = side_force(true, -turn);
  std::printf("  flat %.0f N, rut %.0f and %.0f N, straight %.0f N\n", flat, left, right, side_force(true, 0));
  CHECK(flat < 0);
  CHECK(left < 1.4 * flat);
  CHECK_NEAR(right, -left, 0.1 * std::abs(left));
  CHECK_NEAR(side_force(true, 0), 0, 0.02 * kLoad);
}

TEST(packed_tread_loses_grip_and_clears_at_speed) {
  const auto pull = [](float fill) {
    Rig rig(Ground(kFirmMud, 0.5f));
    rig.drive = Rig::Drive::kSpin;
    rig.run(0.5);
    rig.state.tread_fill = fill;
    rig.omega = 2;
    rig.run(0.1);
    return -rig.result.spin_torque;
  };
  const double clean = pull(0), packed = pull(1);
  std::printf("  torque %.0f clean, %.0f packed\n", clean, packed);
  CHECK(packed < 0.8 * clean);

  const auto fill_after_spin = [](float speed, float start) {
    Rig rig(Ground(kWetMud, 0.5f));
    rig.drive = Rig::Drive::kSpin;
    rig.run(0.2);
    rig.state.tread_fill = start;
    rig.omega = speed / rig.params.radius;
    rig.run(1.5);
    return rig.state.tread_fill;
  };
  CHECK(fill_after_spin(1.5f, 1) > 0.7);
  CHECK(fill_after_spin(1.5f, 0) > 0.1);
  CHECK(fill_after_spin(16, 1) < 0.15);
}

TEST(suction_releases_after_pull) {
  Rig rig(Ground(kWetMud, 0.5f));
  rig.drive = Rig::Drive::kLocked;
  rig.run(10);
  const float held = rig.state.suction;
  CHECK(held > 300);
  rig.vertical = false;
  rig.velocity = {0, 0.1, 0};
  double strongest = 0, released = 0, after = 0;
  rig.run(1.0, [&] {
    strongest = std::min(strongest, rig.result.force.y);
    if (rig.result.suction_released > 0) released += rig.result.suction_released;
    after = rig.result.force.y;
  });
  std::printf("  held %.0f N, pull %.0f N, released %.0f N\n", held, strongest, released);
  CHECK(strongest < -0.7 * held);
  CHECK(released > 0.8 * held);
  CHECK_NEAR(after, 0, 1);
  CHECK(rig.state.suction < 0.1 * held);
}

TEST(force_ripple_below_3_percent_on_flat_firm_ground) {
  double worst = 0;
  for (const float loose : {0.0f, 0.03f}) {
    for (const double degrees : {0.0, 30.0, 45.0}) {
      for (const double kmh : {5.0, 20.0, 60.0, 110.0, 170.0}) {
        Rig rig(Ground(kGravel, loose));
        rig.yaw = degrees * M_PI / 180;
        rig.go(kmh);
        rig.run(1);
        double low = 1e9, high = 0, sum = 0;
        int n = 0;
        rig.run(0.5, [&] {
          low = std::min(low, rig.result.force.y);
          high = std::max(high, rig.result.force.y);
          sum += rig.result.force.y;
          ++n;
        });
        const double mean = sum / n, ripple = std::max(high - mean, mean - low) / mean;
        worst = std::max(worst, ripple);
        if (!CHECK(ripple < 0.03)) std::printf("  %.2f m loose, %.0f deg, %.0f km/h: %.1f %%\n", loose, degrees, kmh, ripple * 100);
      }
    }
  }
  std::printf("  worst ripple %.2f %%\n", worst * 100);
}

TEST(rock_15_cm_never_missed) {
  for (const double kmh : {20.0, 80.0, 150.0}) {
    double weakest = 1e9, strongest = 0;
    for (int start = 0; start < 32; ++start) {
      double impulse[2] = {};
      for (int with = 0; with < 2; ++with) {
        Rig rig(Ground(kGravel, 0));
        rig.go(kmh);
        rig.run(0.2);
        const double v = kmh / 3.6;
        if (with) {
          const double ahead = 0.7 + v * kDt * start / 32;
          rig.rocks.push_back({rig.center + rig.forward() * ahead - Vec3{0, rig.center.y, 0}, {0.075, 0.075, 0.075}, {}});
        }
        // The upward excess alone: over the whole bump the wheel's momentum returns to where it started.
        rig.run(1.4 / v, [&] { impulse[with] += std::max(0.0, rig.result.force.y - kLoad) * kDt; });
      }
      weakest = std::min(weakest, impulse[1] - impulse[0]);
      strongest = std::max(strongest, impulse[1] - impulse[0]);
    }
    std::printf("  %3.0f km/h: impulse %.0f to %.0f N s\n", kmh, weakest, strongest);
    CHECK(weakest > 30);
    CHECK(weakest > 0.8 * strongest);
  }
}

TEST(rock_carries_a_standing_wheel) {
  Rig rig(Ground(kSand, 0.5f));
  rig.rocks.push_back({{0, -0.05, 0}, {0.25, 0.15, 0.25}, {}});
  rig.center.y += 0.15;
  rig.drive = Rig::Drive::kLocked;
  rig.run(3);
  CHECK_IN_RANGE(rig.center.y - rig.params.radius, 0.02, 0.1);
  CHECK_NEAR(rig.result.force.y, kLoad, 0.02 * kLoad);
}

TEST(soil_mass_is_conserved) {
  for (uint8_t kind : {kSand, kWetMud, kFirmMud}) {
    Rig rig(Ground(kind, 0.5f));
    rig.go(60);
    rig.drive = Rig::Drive::kSpin;
    rig.omega *= 1.5f;
    rig.run(2);
    rig.velocity = {};
    rig.run(2);
    CHECK(rig.thrown > 5);
    CHECK_NEAR(rig.net_mass() + rig.thrown + tread_mass(rig.params, rig.state), 0, 1e-3 * rig.thrown + 0.05);
  }
}

TEST(soil_mass_is_conserved_when_the_wheel_wakes_a_tile) {
  for (const double asleep : {5.0, 60.0}) {
    for (const double kmh : {0.0, 60.0}) {
      Rig rig(Ground(kWetMud, 0.5f));
      double taken = 0;
      for (int z = -300; z < 60; ++z) {
        for (int x = -3; x <= 3; ++x) taken += rig.soil.remove(x, z, 0.25 * 1700 * 0.0025);
      }
      for (int i = 0; i < 60; ++i) rig.soil.relax(1.0 / 60, {});
      // Work far away uses up the limit and sends the rut to sleep before it has closed.
      const Vec3 away{170, 0, 170};
      rig.tuning.set("soil.max_awake_tiles", 32);
      for (int i = 0; i < static_cast<int>(asleep * 60); ++i) {
        for (int k = 0; k < 60 && i % 20 == 0; ++k) rig.soil.wake(3000 + k % 30 * 32, 3000 + k / 30 * 32);
        rig.soil.relax(1.0 / 60, away);
      }
      CHECK(!rig.soil.is_awake(0, 0));
      CHECK_NEAR(rig.net_mass() + taken, 0, 0.05);

      rig.center.y = rig.params.radius + rig.soil.height(0, 0) - 0.03;
      rig.go(kmh);
      double previous = rig.net_mass() + taken, largest = 0;
      rig.run(0.3, [&] {
        const double balance = rig.net_mass() + taken + rig.thrown + tread_mass(rig.params, rig.state);
        largest = std::max(largest, std::abs(balance - previous));
        previous = balance;
      });
      std::printf("  %.0f s asleep, %.0f km/h: error %.4f kg, largest in one step %.4f kg\n", asleep, kmh, previous, largest);
      CHECK_NEAR(previous, 0, 0.05);
      CHECK(largest < 0.01);
    }
  }
}

TEST(spinning_wheel_throws_soil_backwards) {
  Rig rig(Ground(kWetMud, 0.5f));
  rig.drive = Rig::Drive::kSpin;
  rig.omega = 20;
  rig.run(0.5);
  CHECK(rig.result.removed_kg > 0);
  CHECK(dot(rig.result.throw_velocity, rig.forward()) < -2);
  CHECK(rig.result.throw_velocity.y > 2);
  CHECK(dot(rig.result.force, rig.forward()) > 0);
  rig.omega = -20;
  rig.run(0.5);
  CHECK(dot(rig.result.throw_velocity, rig.forward()) > 2);
  CHECK(dot(rig.result.force, rig.forward()) < 0);
}

TEST(rut_remains_and_second_pass_is_easier) {
  Rig rig(Ground(kFirmMud, 0.5f));
  const auto pass = [&] {
    rig.center = {0, rig.params.radius, 0};
    rig.state = {};
    rig.go(10);
    rig.run(1);
    double drag = 0;
    rig.run(1, [&] { drag += rig.result.force.z; });
    return drag;
  };
  const double first = pass();
  const float rut = rig.soil.height(0, -2);
  const double second = pass();
  CHECK_IN_RANGE(rut, -0.15, -0.015);
  CHECK(second < 0.75 * first);
}

TEST(locked_wheel_holds_on_a_slope) {
  Rig rig(Ground(kGravel, 0.03f, std::tan(20 * M_PI / 180)));
  rig.towed = false;
  rig.drive = Rig::Drive::kLocked;
  rig.center.y = rig.params.radius / std::cos(20 * M_PI / 180);
  double fastest = 0;
  rig.run(4, [&] {
    if (rig.steps > 960) fastest = std::max(fastest, length(rig.velocity));
  });
  std::printf("  creeps at %.4f m/s\n", fastest);
  CHECK(std::abs(rig.center.z) < 0.05);
  CHECK(fastest < 0.01);
}

TEST(locked_wheel_holds_on_a_sloping_rock) {
  for (const double degrees : {5.0, 10.0, 20.0, -20.0}) {
    for (const double yaw : {0.0, M_PI / 2}) {
      const double angle = degrees * M_PI / 180;
      Rig rig(Ground(kGravel, 0));
      rig.towed = false;
      rig.drive = Rig::Drive::kLocked;
      rig.yaw = yaw;
      rig.rocks.push_back({{0, 2, 0}, {20, 1, 20}, Quat::from_axis_angle({1, 0, 0}, angle)});
      rig.center.y = 2 + (1 + rig.params.radius) / std::cos(angle);
      double fastest = 0;
      rig.run(2);
      const Vec3 settled = rig.center;
      rig.run(3, [&] { fastest = std::max(fastest, length(rig.velocity)); });
      std::printf("  %.0f deg, heading %.0f: moved %.4f m, creeps at %.4f m/s\n", degrees, yaw * 180 / M_PI,
                  length(rig.center - settled), fastest);
      CHECK(length(rig.center - settled) < 0.005);
      CHECK(std::abs(rig.center.z) < 0.05);
      CHECK(fastest < 0.01);
    }
  }
}

TEST(wheel_square_to_a_side_slope_is_not_pushed_down_it) {
  for (const double degrees : {10.0, 20.0, -20.0}) {
    const double angle = degrees * M_PI / 180;
    Rig rig(Ground(kGravel, 0, static_cast<float>(std::tan(angle))));
    rig.params.base_friction = 0;
    const Quat slope = Quat::from_axis_angle({1, 0, 0}, angle);
    const Vec3 center = slope * Vec3{0, rig.params.radius - 0.02, 0};
    const TireResult square = step_tire(rig.params, rig.state, {center, center, {}, slope * Quat::from_axis_angle({0, 1, 0}, M_PI / 2), 0},
                                        rig.soil, {}, kDt);
    const TireResult upright = step_tire(rig.params, rig.state, {center, center, {}, Quat::from_axis_angle({0, 1, 0}, M_PI / 2), 0},
                                         rig.soil, {}, kDt);
    const Vec3 down = slope * Vec3{0, 0, 1};
    std::printf("  %.0f deg: %.3f of the load along the slope, %.3f with an upright wheel\n", degrees,
                dot(square.force, down) / length(square.force), dot(upright.force, down) / length(upright.force));
    CHECK(length(square.force) > 1000);
    CHECK_NEAR(dot(square.force, down) / length(square.force), 0, 0.03);
    CHECK_NEAR(dot(upright.force, down) / length(upright.force), 0, 0.05);
  }
}

TEST(rock_friction_is_limited_and_forgotten_after_contact) {
  const double angle = 45 * M_PI / 180;
  Rig rig(Ground(kGravel, 0));
  rig.towed = false;
  rig.drive = Rig::Drive::kLocked;
  rig.rocks.push_back({{0, 2, 0}, {20, 1, 20}, Quat::from_axis_angle({1, 0, 0}, angle)});
  rig.center.y = 2 + (1 + rig.params.radius) / std::cos(angle);
  rig.run(1);
  CHECK(length(rig.velocity) > 1);
  CHECK(length(rig.state.rock_shear) > 0);
  rig.rocks.clear();
  rig.center.y += 2;
  rig.step();
  CHECK(length(rig.state.rock_shear) == 0);
}

TEST(wheel_drives_up_a_rock_with_little_slip) {
  const double angle = 20 * M_PI / 180;
  Rig rig(Ground(kGravel, 0));
  rig.towed = false;
  rig.rocks.push_back({{0, 2, 0}, {200, 1, 200}, Quat::from_axis_angle({1, 0, 0}, angle)});
  rig.center.y = 2 + (1 + rig.params.radius) / std::cos(angle);
  rig.torque = static_cast<float>(1.3 * kLoad * std::tan(angle) * rig.params.radius);
  rig.run(1.5);
  const double v = dot(rig.velocity, rig.forward()), slip = std::abs(rig.omega) * rig.params.radius - v;
  std::printf("  %.2f m/s uphill, slip %.3f m/s\n", v, slip);
  CHECK(v > 0.5);
  CHECK(slip < 0.2 * v);
}

TEST(any_attitude_and_bad_input_stay_finite) {
  Rig rig(Ground(kWetMud, 0.5f));
  for (int i = 0; i < 400; ++i) {
    const double a = i * 0.37;
    const Quat rot = Quat::from_axis_angle(normalized(Vec3{std::sin(a), std::cos(a * 1.3), std::sin(a * 0.7)}), a);
    const Vec3 center{0, 0.05 * (i % 12), 0};
    const WheelMotion motion{center, center - Vec3{0.03, 0.01, 0}, {30, 10, 0}, rot, static_cast<float>(i % 80 - 40)};
    const TireResult r = step_tire(rig.params, rig.state, motion, rig.soil, {}, kDt);
    CHECK(is_finite(r.force) && is_finite(r.moment) && std::isfinite(r.spin_torque) && length(r.force) < 6e5);
  }
  const WheelMotion broken{{NAN, 0, 0}, {}, {}, {}, 0};
  CHECK(is_finite(step_tire(rig.params, rig.state, broken, rig.soil, {}, kDt).force));
  CHECK(std::isfinite(rig.soil.total_mass()));
}

TEST(wheel_on_its_side_is_carried) {
  Rig rig(Ground(kGravel, 0));
  const Quat rot = Quat::from_axis_angle({0, 0, 1}, M_PI / 2);
  const WheelMotion motion{{0, 0.14, 0}, {0, 0.14, 0}, {}, rot, 0};
  const TireResult r = step_tire(rig.params, rig.state, motion, rig.soil, {}, kDt);
  CHECK(r.force.y > 2000);
  CHECK(std::abs(r.force.x) < 1);
}

// A wheel lying flat on hard ground that rises towards -z, pushed with a constant force in the plane of the ground.
struct Fallen {
  double moved, creep;
  float omega;
};
Fallen push_fallen_wheel(double degrees, double push, float omega) {
  constexpr double kMass = 500, kWeight = kMass * 9.81;
  const double angle = degrees * M_PI / 180;
  Rig rig(Ground(kGravel, 0, static_cast<float>(std::tan(angle))));
  const Quat rot = Quat::from_axis_angle({1, 0, 0}, angle) * Quat::from_axis_angle({0, 0, 1}, M_PI / 2);
  const Vec3 across = Quat::from_axis_angle({1, 0, 0}, angle) * Vec3{0, 0, 1};
  Vec3 center{0, 0.16 / std::cos(angle), 0}, velocity, settled;
  Fallen fallen{0, 0, omega};
  for (int i = 0; i < 6 * 960; ++i) {
    const Vec3 previous = center;
    center += velocity * static_cast<double>(kDt);
    const TireResult r = step_tire(rig.params, rig.state, {center, previous, velocity, rot, fallen.omega}, rig.soil, {}, kDt);
    velocity += (r.force + Vec3{0, -kWeight, 0} + across * (push * kWeight)) * (kDt / kMass);
    fallen.omega = advance_spin(fallen.omega, r.spin_torque, r.spin_damping, kInertia, kDt);
    if (i == 960) settled = center;
    if (i > 5 * 960) fallen.creep = std::max(fallen.creep, length(velocity));
  }
  fallen.moved = length(center - settled);
  return fallen;
}

TEST(wheel_on_its_side_holds_until_pushed_harder_than_its_friction) {
  const auto held = [](const char* what, const Fallen& f) {
    std::printf("  %s: moved %.4f m, creeps at %.5f m/s\n", what, f.moved, f.creep);
    CHECK(f.moved < 0.005);
    CHECK(f.creep < 0.002);
  };
  held("flat, pushed with 0.3 g", push_fallen_wheel(0, 0.3, 0));
  held("20 deg slope", push_fallen_wheel(20, 0, 0));
  CHECK(push_fallen_wheel(0, 0.9, 0).moved > 3);
  // Steeper ground would count as carrying an upright wheel, so the last part of the pull is a push.
  const Fallen steep = push_fallen_wheel(30, 0.3, 0);
  std::printf("  30 deg slope, pushed with 0.3 g: moved %.1f m\n", steep.moved);
  CHECK(steep.moved > 3);
}

TEST(spin_of_a_wheel_on_its_side_dies_down) {
  const Fallen f = push_fallen_wheel(0, 0, 20);
  std::printf("  %.5f rad/s after 6 s\n", f.omega);
  CHECK(std::abs(f.omega) < 0.01);
}

TEST(sliders_reach_the_tyre) {
  Tuning tuning;
  TireParams params;
  params.add_tunables(tuning);
  CHECK(tuning.set("tire.pressure_bar", 2));
  CHECK(tuning.set("tire.lift", 0.2f));
  CHECK_NEAR(params.pressure, 1.5e5, 1);
  params.apply_tuning();
  CHECK_NEAR(params.pressure, 2e5, 1);
  CHECK_NEAR(params.lift, 0.2, 1e-6);
  CHECK(params.slip_sinkage == 0);
}

TEST(slip_sinkage_fallback_sinks_deeper) {
  const auto sink = [](float amount) {
    Rig rig(Ground(kSand, 0.5f));
    rig.params.dig_efficiency = 0;
    rig.params.slip_sinkage = amount;
    return dig(kSand, 2, 8, &rig);
  };
  CHECK(sink(0.5f) > sink(0) + 0.02);
}

TEST(rolling_wheelspin_churns_the_soil_but_gentle_slip_does_not) {
  const auto sink = [](double kmh, float amount, float churn_speed, double slip) {
    Rig rig(Ground(kWetMud, 0.5f));
    rig.params.dig_efficiency = 0;
    rig.params.slip_sinkage = amount;
    rig.params.churn_speed = churn_speed;
    rig.go(kmh);
    rig.omega = static_cast<float>((kmh / 3.6 + slip) / rig.params.radius);
    rig.drive = Rig::Drive::kSpin;
    rig.run(1.5);
    double sum = 0;
    rig.run(0.5, [&] { sum += rig.state.sinkage; });
    return sum / 480;
  };
  const double plain = sink(10, 0, 0, 5), spun = sink(10, 0.4f, 2, 5);
  const double gentle = sink(10, 0.4f, 2, 0.5) - sink(10, 0, 0, 0.5);
  const double standing = sink(0, 0.4f, 2, 5) - sink(0, 0, 0, 5);
  std::printf("  5 m/s of slip at 10 km/h: %.1f cm, %.1f churned; 0.5 m/s adds %.1f cm; on the spot adds %.1f cm\n",
              100 * plain, 100 * spun, 100 * gentle, 100 * standing);
  CHECK(spun > plain + 0.05);
  CHECK(gentle < 0.02);
  CHECK_NEAR(standing, 0, 0.005);
}

TEST(substep_is_fast_enough) {
  for (const double slip : {0.0, 8.0}) {
    Rig rig(Ground(kWetMud, 0.5f));
    rig.go(30);
    rig.drive = Rig::Drive::kSpin;
    rig.omega += static_cast<float>(slip / rig.params.radius);
    rig.run(1);
    double best = 1e9;
    for (int round = 0; round < 5; ++round) {
      std::chrono::duration<double> spent{};
      for (int i = 0; i < 960; ++i) {
        const Vec3 previous = rig.center;
        rig.center += rig.velocity * static_cast<double>(kDt);
        const WheelMotion motion{rig.center, previous, rig.velocity, {}, rig.omega};
        const auto start = std::chrono::steady_clock::now();
        rig.result = step_tire(rig.params, rig.state, motion, rig.soil, {}, kDt);
        spent += std::chrono::steady_clock::now() - start;
        rig.velocity.y += kDt * (rig.result.force.y - rig.load) / 65;
        rig.velocity.y /= 1 + kDt * 2500 / 65;
        if (i % 16 == 0) rig.soil.relax(1.0 / 60, rig.center);
      }
      best = std::min(best, spent.count() / 960);
    }
    std::printf("  %.2f us per wheel substep, slip %.0f m/s\n", best * 1e6, slip);
#ifdef NDEBUG
    CHECK(best < 20e-6);
#endif
  }
}

// Prints the behaviour that the sliders change; the limits are checked above.
TEST(measurements) {
  for (uint8_t kind : {kWetMud, kFirmMud, kSand, kGravel}) {
    for (double kmh : {5.0, 20.0, 40.0, 80.0, 120.0}) {
      const Towed t = tow(kind, kmh);
      std::printf("  %-9s %3.0f km/h: drag %5.0f N, sinkage %5.1f cm, load %5.0f N, ripple %4.1f %%\n", kNames[kind],
                  kmh, t.drag, t.sinkage * 100, t.load, t.ripple * 100);
    }
  }
  for (uint8_t kind : {kWetMud, kFirmMud, kSand}) {
    std::printf("  %-9s dug %4.1f cm in 3 s at 8 m/s, %4.1f cm at 1 m/s\n", kNames[kind], dig(kind, 3, 8) * 100,
                dig(kind, 3, 1) * 100);
  }
}
