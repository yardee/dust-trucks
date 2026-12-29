#include "test.h"

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "base/json.h"
#include "soil/materials.h"
#include "soil/soil_field.h"
#include "vehicle/vehicle.h"

using namespace dt;

namespace {

enum : uint8_t { kSand, kWetMud, kFirmMud, kGravel };
constexpr float kDt = 1.0f / 240;
constexpr double kWeight = 2000 * 9.81;
constexpr double kDegree = M_PI / 180;

struct Ground : TerrainSource {
  uint8_t kind;
  float depth;
  std::function<float(float, float)> shape;

  Ground(uint8_t kind, float depth, std::function<float(float, float)> shape = {})
      : kind(kind), depth(depth), shape(std::move(shape)) {}
  float height(float x, float z) const override { return shape ? shape(x, z) : 0.0f; }
  uint8_t material(float, float) const override { return kind; }
  float loose_depth(float, float) const override { return depth; }
  float moisture(float, float) const override {
    constexpr float kMoisture[] = {0.08f, 0.35f, 0.18f, 0.06f};
    return kMoisture[kind];
  }
};
Ground gravel(std::function<float(float, float)> shape = {}) { return {kGravel, 0.03f, std::move(shape)}; }
Ground wet_mud(std::function<float(float, float)> shape = {}) { return {kWetMud, 0.5f, std::move(shape)}; }

const Materials& materials() {
  static const Materials table = load_materials(DT_DATA_DIR "/materials.json");
  return table;
}
VehicleParams race_truck() {
  VehicleParams params = load_vehicle(DT_DATA_DIR "/vehicles/race_truck.json");
  params.tire.materials = &materials();
  return params;
}

struct Drive {
  Ground ground;
  Tuning tuning;
  SoilField soil;
  Vehicle truck;
  std::vector<Rock> rocks;
  DriveInput input;
  uint64_t steps = 0;
  double thrown = 0;

  explicit Drive(const Ground& g, const VehicleParams& params = race_truck())
      : ground(g), soil(materials(), ground, tuning), truck(params, tuning) {
    soil.set_thread_count(1);
    truck.reset({}, 0);
  }
  const VehicleState& state() const { return truck.state(); }
  const Body& body() const { return truck.state().body; }
  Vec3 axis(const Vec3& local) const { return body().rotation * local; }
  double speed() const { return length(body().velocity); }
  double time() const { return static_cast<double>(steps) * kDt; }
  bool finite() const {
    return is_finite(body().position) && is_finite(body().velocity) && is_finite(body().spin) &&
           std::isfinite(body().rotation.w);
  }
  float wheel_load() const {
    float sum = 0;
    for (const WheelState& w : state().wheel) sum += w.load;
    return sum;
  }
  double slip() const { return state().wheel[2].omega * 0.46 - state().forward_speed; }

  void step() {
    truck.step(input, soil, rocks, kDt);
    for (const WheelState& w : state().wheel) {
      for (const Thrown& t : w.thrown) thrown += t.kg;
    }
    if (++steps % 4 == 0) soil.relax(1.0 / 60, body().position);
  }
  template <class F>
  void run(double seconds, F&& each) {
    for (int i = 0, n = static_cast<int>(std::lround(seconds / kDt)); i < n; ++i) {
      step();
      each();
    }
  }
  void run(double seconds) {
    run(seconds, [] {});
  }
  double balance() const {
    double sum = soil.total_mass() - soil.original_mass() + thrown;
    for (const WheelState& w : state().wheel) sum += tread_mass(truck.params().tire, w.tire);
    return sum;
  }
};

// The truck after it has reached its top speed on gravel; tests continue from a copy.
const Body& at_top_speed(double* time_to_100 = nullptr) {
  static double hundred = 0;
  static const Body body = [] {
    Drive d(gravel());
    d.run(1);
    d.input.throttle = 1;
    const double start = d.time();
    d.run(30, [&] {
      if (hundred == 0 && d.state().forward_speed > 100 / 3.6) hundred = d.time() - start;
    });
    return d.body();
  }();
  if (time_to_100) *time_to_100 = hundred;
  return body;
}

// Two ruts at the distance of the wheels, crossing the origin of `at` at an angle to the -z direction.
std::function<float(float, float)> ruts(float depth, double degrees, Vec3 at, float aside) {
  const float c = static_cast<float>(std::cos(degrees * kDegree)), s = static_cast<float>(std::sin(degrees * kDegree));
  return [=](float x, float z) {
    if (degrees == 0 && z > static_cast<float>(at.z)) return 0.0f;
    const float dx = x - static_cast<float>(at.x), dz = z - static_cast<float>(at.z);
    const float across = dx * c + dz * s - aside;
    return std::abs(std::abs(across) - 0.99f) < 0.175f ? -depth : 0.0f;
  };
}

}  // namespace

TEST(rests_level_within_5_mm) {
  for (const Ground& ground : {Ground(kGravel, 0), gravel()}) {
    Drive d(ground);
    d.run(4);
    double low = 1e9, high = -1e9;
    for (const double x : {-1.15, 1.15}) {
      for (const double z : {-1.5, 1.5}) {
        const double y = d.body().to_world({x, 0, z}).y;
        low = std::min(low, y);
        high = std::max(high, y);
      }
    }
    std::printf("  centre of mass at %.1f mm, corners differ by %.1f mm, moves at %.5f m/s\n", d.body().position.y * 1000,
                (high - low) * 1000, d.speed());
    CHECK(high - low < 0.005);
    CHECK(d.speed() < 0.002);
    CHECK_NEAR(d.wheel_load(), kWeight, 0.01 * kWeight);
    if (ground.depth == 0) CHECK_NEAR(d.body().position.y, 0.65, 0.005);
  }
}

TEST(accelerates_to_100_kmh_on_gravel_in_4_to_7_s) {
  double seconds = 0;
  at_top_speed(&seconds);
  std::printf("  %.2f s\n", seconds);
  CHECK_IN_RANGE(seconds, 4, 7);
}

TEST(top_speed_165_to_175) {
  const double kmh = length(at_top_speed().velocity) * 3.6;
  std::printf("  %.1f km/h\n", kmh);
  CHECK_IN_RANGE(kmh, 165, 175);
}

TEST(stable_at_170_over_ruts) {
  for (const float depth : {0.05f, 0.10f}) {
    for (const double degrees : {0.0, 15.0, 90.0}) {
      // On the edge of the ruts, where they pull hardest, as well as in them.
      for (const float aside : {0.0f, 0.17f}) {
        if (degrees > 0 && aside > 0) continue;
        const Body& start = at_top_speed();
        const Vec3 at = start.position - Vec3{0, 0, 5};
        Drive d(gravel(ruts(depth, degrees, at, aside)));
        d.truck.place(start);
        d.input.throttle = 1;
        double largest = 0, late = 0, height = 0;
        d.run(0.1);
        for (int i = 0; i < 480; ++i) {
          d.step();
          const double yaw = std::abs(d.body().spin.y) / kDegree;
          largest = std::max(largest, yaw);
          height = std::max(height, d.body().position.y);
          if (i >= 360) late = std::max(late, yaw);
        }
        std::printf("  %2.0f cm, %2.0f deg, aside %.2f m: yaw %.1f deg/s, %.2f after 1.5 s, %.0f km/h, highest %.2f m\n",
                    depth * 100, degrees, aside, largest, late, d.speed() * 3.6, height);
        CHECK(d.finite());
        CHECK(d.speed() * 3.6 > 140);
        CHECK(late < 5);
        CHECK(d.axis({0, 1, 0}).y > 0.98);
      }
    }
  }
}

TEST(belly_on_mud_unloads_wheels) {
  const auto in_ruts = [](float depth) {
    Drive d(wet_mud([=](float x, float) { return std::abs(std::abs(x) - 0.99f) < 0.3f ? -depth : 0.0f; }));
    d.run(6);
    // Suction pulls the wheels down, so the parts may add up to more than the weight.
    const double all = d.wheel_load() + d.state().underbody_load;
    std::printf("  ruts %.0f cm: wheels carry %.0f N, floor %.0f N, floor %.1f cm deep\n", depth * 100, d.wheel_load(),
                d.state().underbody_load, d.state().underbody_depth * 100);
    CHECK_IN_RANGE(all, 0.97 * kWeight, 1.15 * kWeight);
    return d.wheel_load() / kWeight;
  };
  CHECK(in_ruts(0) > 0.95);
  CHECK(in_ruts(0.5f) < 0.7);
}

TEST(no_jitter) {
  // Standing on a 20 degree slope, uphill and across.
  for (const float heading : {0.0f, static_cast<float>(M_PI / 2)}) {
    Drive d(gravel([](float, float z) { return -std::tan(20 * static_cast<float>(kDegree)) * z; }));
    d.truck.reset({0, 0.05, 0}, heading);
    Body tilted = d.body();
    tilted.rotation = Quat::from_axis_angle({1, 0, 0}, 20 * kDegree) * tilted.rotation;
    tilted.position = tilted.rotation * Vec3{0, 0.66, 0};
    d.truck.place(tilted);
    d.input.brake = 1;
    d.run(4);
    const Vec3 settled = d.body().position;
    double fastest = 0;
    d.run(3, [&] { fastest = std::max({fastest, d.speed(), length(d.body().spin)}); });
    std::printf("  on a slope: moves %.4f m in 3 s, at most %.5f m/s\n", length(d.body().position - settled), fastest);
    CHECK(length(d.body().position - settled) < 0.005);
    CHECK(fastest < 0.005);
  }

  Drive bogged(wet_mud());
  bogged.run(1);
  bogged.input.throttle = 1;
  bogged.run(6);
  // Shaking is judged by the change of velocity from step to step, sinking and creeping are not shaking.
  double shake = 0, turn = 0, sway = 0;
  Vec3 velocity = bogged.body().velocity, spin = bogged.body().spin;
  const int n = 480;
  for (int i = 0; i < n; ++i) {
    bogged.step();
    shake += length_squared((bogged.body().velocity - velocity) / kDt) / n;
    turn += length_squared((bogged.body().spin - spin) / kDt) / n;
    sway = std::max(sway, length(bogged.body().spin));
    velocity = bogged.body().velocity;
    spin = bogged.body().spin;
  }
  std::printf("  bogged at full throttle: %.2f m/s2, %.2f rad/s2 rms, at most %.3f rad/s, %.2f m/s forward\n",
              std::sqrt(shake), std::sqrt(turn), sway, bogged.state().forward_speed);
  CHECK(std::sqrt(shake) < 1);
  CHECK(std::sqrt(turn) < 1);
  CHECK(sway < 0.1);

  Drive dropped(gravel());
  dropped.truck.reset({0, 2, 0}, 0);
  double lowest = 1e9, impact = 0;
  dropped.run(1.2, [&] {
    lowest = std::min(lowest, dropped.body().position.y);
    impact = std::max<double>(impact, dropped.state().impact);
  });
  double rebound = 0;
  dropped.run(1.8, [&] { rebound = std::max(rebound, dropped.body().position.y); });
  double fastest = 0;
  dropped.run(1, [&] { fastest = std::max({fastest, dropped.speed(), length(dropped.body().spin)}); });
  std::printf("  dropped from 2 m: lowest %.2f m, impact %.2f, rebound to %.2f m, %.4f m/s after 3 s\n", lowest, impact, rebound,
              fastest);
  CHECK_IN_RANGE(lowest, 0.3, 0.55);
  CHECK(impact > 0.2);
  CHECK(rebound < 0.8);
  CHECK(fastest < 0.01);
}

TEST(upside_down_in_mud_is_stable_and_reset_recovers) {
  for (const double roll : {90.0, 150.0, 180.0}) {
    Drive d(wet_mud());
    d.truck.place({{0, 1.6, 0}, {}, Quat::from_axis_angle({0, 0, 1}, roll * kDegree), {}});
    d.input.throttle = 0.5f;
    d.run(5);
    d.input.throttle = 0;
    d.run(2);  // until the wheels have run down
    const Vec3 settled = d.body().position;
    double fastest = 0, shake = 0;
    Vec3 velocity = d.body().velocity;
    d.run(3, [&] {
      fastest = std::max({fastest, d.speed(), length(d.body().spin)});
      shake += length_squared((d.body().velocity - velocity) / kDt) / 720;
      velocity = d.body().velocity;
    });
    std::printf("  rolled %.0f deg: up.y %.2f, centre at %.2f m, %.4f m/s, %.3f m/s2 rms, moves %.4f m\n", roll,
                d.axis({0, 1, 0}).y, d.body().position.y, fastest, std::sqrt(shake), length(d.body().position - settled));
    CHECK(d.finite());
    CHECK(d.axis({0, 1, 0}).y < 0.5);
    CHECK(d.body().position.y > 0);
    // The mud pushed aside is still flowing back, so the truck settles slowly instead of standing dead still.
    CHECK(length(d.body().position - settled) < 0.02);
    CHECK(fastest < 0.05);
    CHECK(std::sqrt(shake) < 0.3);

    d.truck.reset({d.body().position.x, 0.1, d.body().position.z}, 1);
    d.run(3);
    CHECK(d.finite());
    CHECK(d.axis({0, 1, 0}).y > 0.95);
    CHECK_NEAR(d.wheel_load(), kWeight, 0.1 * kWeight);
  }
}

TEST(releases_when_rocked) {
  // Bogged by spinning the wheels. Then full throttle, light throttle, or changing direction whenever the truck
  // loses its swing, as a driver does by feel.
  enum Way { kFull, kLight, kRocking };
  const auto escape = [](double spun, Way way) {
    Drive d(wet_mud());
    d.run(1);
    d.input.throttle = 1;
    d.run(spun);
    d.input.throttle = 0;
    d.run(0.5);
    const double start = d.body().position.z;
    double farthest = 0, since = 0, fastest = 0;
    d.run(way == kFull ? 15 : 20, [&] {
      double sign = d.input.reverse ? -1 : 1;
      const double v = sign * d.state().forward_speed;
      since += kDt;
      fastest = std::max(fastest, v);
      if (way == kRocking && since > 0.4 && v < 0.2 * std::max(fastest, 0.1)) {
        d.input.reverse = !d.input.reverse;
        sign = -sign;
        since = fastest = 0;
      }
      d.input.throttle = way == kFull ? 1 : static_cast<float>(std::clamp(0.06 + 0.4 * (0.8 - sign * d.slip()), 0.0, 1.0));
      farthest = std::max(farthest, std::abs(d.body().position.z - start));
    });
    return farthest;
  };
  for (const double spun : {0.2, 0.6, 1.5, 2.0}) {
    const double full = escape(spun, kFull), light = escape(spun, kLight), rocking = escape(spun, kRocking);
    std::printf("  after %.1f s of wheelspin: full throttle moves %.2f m, light throttle %.2f m, rocking %.2f m\n", spun,
                full, light, rocking);
    CHECK(full < 1);
    CHECK(rocking > 4);
    if (spun < 0.5) CHECK(light > 4);
  }
}

TEST(vehicle_file_errors_name_the_key) {
  const auto message = [](const std::string& text) {
    try {
      load_vehicle(parse_json(text, "truck.json"));
    } catch (const std::exception& e) {
      return std::string(e.what());
    }
    return std::string("no error");
  };
  CHECK(message("{}").find("mass_kg") != std::string::npos);
  CHECK(message("{\"mass_kg\": -5}").find("mass_kg") != std::string::npos);
  const VehicleParams p = race_truck();
  CHECK_NEAR(p.drivetrain.power, 290e3, 1);
  CHECK_NEAR(p.sprung_mass(), 1740, 0.1);
}

TEST(body_leans_in_corners_and_dives_under_brakes) {
  Drive d(gravel());
  d.input.throttle = 1;
  d.run(1.5);
  const double squat = std::asin(d.axis({0, 0, -1}).y) / kDegree;
  d.run(2.5);
  d.input.throttle = 0.35f;
  d.input.steer = 0.35f;
  double sum = 0, across = 0;
  d.run(1);
  d.run(1, [&] {
    sum += std::asin(d.axis({1, 0, 0}).y) / kDegree / 240;
    across += std::abs(d.body().spin.y) * d.speed() / 9.81 / 240;
  });
  d.input.steer = 0;
  d.run(1.5);
  d.input.throttle = 0;
  d.input.brake = 1;
  double dive = 0;
  d.run(0.6, [&] { dive = std::min(dive, std::asin(d.axis({0, 0, -1}).y) / kDegree); });
  std::printf("  squats %.1f deg, leans %.1f deg at %.2f g, dives %.1f deg\n", squat, sum, across, dive);
  CHECK_IN_RANGE(squat, 1, 6);
  CHECK_IN_RANGE(sum / across, 4, 14);
  CHECK_IN_RANGE(dive, -6, -1);
}

TEST(slides_sideways_without_rolling) {
  // The truck tips once it is slowed by more than half its track over the height of its centre of mass.
  constexpr double kTipping = 0.99 / 0.65;
  struct Case {
    uint8_t kind;
    float loose;
    double most_g;
  };
  // Soil heaped up beside the wheels may slow it a little more, but not for long enough to turn it over.
  for (const Case& c : {Case{kGravel, 0.015f, 1.2}, Case{kGravel, 0.04f, kTipping}, Case{kFirmMud, 0.3f, 1.2 * kTipping}}) {
    for (const double speed : {10.0, 20.0, 30.0}) {
      Drive d(Ground(c.kind, c.loose));
      d.run(1);
      Body body = d.body();
      body.velocity = {speed, 0, 0};
      d.truck.place(body);
      const double rest = body.position.y;
      double before = speed, felt = 0, most = 0, upright = 1, highest = 0;
      d.run(2, [&] {
        const double now = d.body().velocity.x;
        // What lasts for about 0.1 s; shorter knocks come from the suspension.
        felt += ((before - now) / kDt / 9.81 - felt) * 0.05;
        before = now;
        most = std::max(most, felt);
        upright = std::min(upright, d.axis({0, 1, 0}).y);
        highest = std::max(highest, d.body().position.y - rest);
      });
      std::printf("  %s %4.1f cm, %2.0f m/s: slowed by up to %.2f g, upright %.2f, rises %.2f m, %.1f m/s left\n",
                  c.kind == kGravel ? "gravel" : "firm mud", c.loose * 100, speed, most, upright, highest, d.speed());
      CHECK(d.finite());
      CHECK(upright > 0.9);
      CHECK_IN_RANGE(most, 0.5, c.most_g);
      CHECK(highest < 0.3);
    }
  }
}

TEST(full_lock_at_speed_slides_instead_of_rolling) {
  for (const double kmh : {60.0, 100.0, 170.0}) {
    for (const float throttle : {0.0f, 0.3f, 1.0f}) {
      Drive d(Ground(kGravel, 0.015f));
      Body body = at_top_speed();
      body.velocity *= kmh / 3.6 / length(body.velocity);
      d.truck.place(body);
      d.input.throttle = throttle;
      d.run(0.2);
      d.input.steer = 1;
      double upright = 1, highest = 0;
      d.run(4, [&] {
        upright = std::min(upright, d.axis({0, 1, 0}).y);
        highest = std::max(highest, d.body().position.y);
      });
      std::printf("  %3.0f km/h, throttle %.1f: upright %.2f, centre of mass up to %.2f m, %.0f km/h left\n", kmh, throttle,
                  upright, highest, d.speed() * 3.6);
      CHECK(d.finite());
      CHECK(upright > 0.9);
      CHECK(highest < 1);
    }
  }
}

TEST(throttle_steers_the_truck) {
  // The same corner on gravel, then with the throttle opened or closed.
  const auto corner = [](float throttle) {
    Drive d(gravel());
    d.input.throttle = 1;
    d.run(3);
    d.input.steer = -0.4f;
    d.input.throttle = 0.35f;
    d.run(1.5);
    d.input.throttle = throttle;
    double widest = 0;
    d.run(1.5, [&] {
      const Vec3 v = conjugate(d.body().rotation) * d.body().velocity;
      widest = std::max(widest, std::abs(std::atan2(v.x, -v.z)) / kDegree);
    });
    std::printf("  throttle %.2f: slides at up to %.1f deg, turns %.0f deg/s at %.0f km/h\n", throttle, widest,
                d.body().spin.y / kDegree, d.speed() * 3.6);
    CHECK(d.axis({0, 1, 0}).y > 0.9);
    return widest;
  };
  const double held = corner(0.35f), open = corner(1);
  CHECK(open > held + 5);
}

TEST(flies_over_a_crest_and_lands_on_its_wheels) {
  // A dune 1.8 m high that rises over 20 m and falls away twice as steeply.
  const float crest = -80;
  Drive d(gravel([=](float, float z) {
    const float before = (z - crest) / 20, after = (crest - z) / 10;
    if (before > 1 || after > 1) return 0.0f;
    return before > 0 ? 1.8f * (1 - before) * (1 - before) * (1 + before) : 1.8f * (1 - after);
  }));
  d.input.throttle = 1;
  double airborne = 0, lowest_up = 1;
  d.run(12, [&] {
    if (d.wheel_load() < 1) airborne += kDt;
    lowest_up = std::min(lowest_up, d.axis({0, 1, 0}).y);
    d.input.throttle = d.body().position.z > crest ? 0.8f : 0.3f;
  });
  std::printf("  %.2f s in the air, leans to up.y %.2f\n", airborne, lowest_up);
  CHECK(d.body().position.z < crest - 20);
  CHECK(airborne > 0.5);
  CHECK(lowest_up > 0.8);
  CHECK(d.finite());
}

TEST(rides_softly_over_rough_ground_and_leaves_whoops) {
  const auto ride = [](std::function<float(float, float)> shape, double kmh) {
    Drive d(gravel(std::move(shape)));
    Body start = d.body();
    start.velocity = {0, 0, -kmh / 3.6};
    d.truck.place(start);
    double shake = 0, airborne = 0, shortest = 1, longest = 0;
    int n = 0;
    double before = 0;
    d.run(4, [&] {
      d.input.throttle = static_cast<float>(std::clamp((kmh / 3.6 - d.state().forward_speed) * 0.4 + 0.15, 0.0, 1.0));
      const double vertical = d.body().velocity.y, acceleration = (vertical - before) / kDt;
      before = vertical;
      if (d.time() < 1) return;
      ++n;
      shake += acceleration * acceleration;
      for (const WheelState& w : d.state().wheel) {
        airborne += w.load <= 0 ? 0.25 : 0;
        shortest = std::min<double>(shortest, w.compression);
        longest = std::max<double>(longest, w.compression);
      }
    });
    std::printf("  %.0f km/h: body %.1f m/s2 rms, wheels off the ground %.0f %%, struts move %.0f cm\n", kmh, std::sqrt(shake / n),
                100 * airborne / n, (longest - shortest) * 100);
    CHECK(d.finite());
    CHECK(d.axis({0, 1, 0}).y > 0.9);
    CHECK(longest < 0.36);
    return std::array{std::sqrt(shake / n), airborne / n, longest - shortest};
  };
  const auto rough = ride([](float x, float z) {
    return 0.04f * (std::sin(2.1f * x + 1) * std::sin(2.7f * z) + 0.6f * std::sin(5.3f * z + 4.1f * x));
  }, 60);
  CHECK(rough[0] < 3);
  CHECK(rough[2] > 0.05);
  const auto whoops = ride([](float, float z) { return 0.125f * (1 - std::cos(z * 2 * static_cast<float>(M_PI) / 5)); }, 60);
  CHECK(whoops[1] > 0.2);
  CHECK(whoops[2] > 0.2);
}

TEST(tumbling_stays_finite_and_gains_no_energy) {
  for (int k = 0; k < 12; ++k) {
    Drive d(k % 3 == 0 ? wet_mud() : k % 3 == 1 ? gravel() : Ground(kSand, 0.5f));
    for (int i = 0; i < 12; ++i) d.rocks.push_back({{4 * std::sin(2.0 * i), 0.1, -5.0 - 3 * i}, {0.3, 0.3, 0.25}, {}});
    const double a = 1.7 * k;
    d.truck.place({{0, 2.5, 0}, {3 * std::sin(a), -4, -9.0 * (k % 4 + 1)},
                   Quat::from_axis_angle(normalized(Vec3{std::sin(a), std::cos(1.3 * a), std::sin(0.7 * a)}), a),
                   {5 * std::sin(2 * a), 4 * std::cos(a), 8 * std::sin(3 * a)}});
    const auto energy = [&] { return length_squared(d.body().velocity) / 2 + 9.81 * d.body().position.y; };
    const double first = energy();
    double most = 0, lowest = 9;
    d.run(4, [&] {
      most = std::max(most, energy());
      lowest = std::min(lowest, d.body().position.y);
    });
    CHECK(d.finite());
    CHECK(most < 1.1 * first + 10);
    CHECK(lowest > 0);
    CHECK(length(d.body().velocity) < 0.9 * std::sqrt(2 * first));
  }
}

TEST(a_minute_of_wheelspin_rests_on_the_firm_base) {
  Drive d(wet_mud());
  d.run(0.5);
  d.input.throttle = 1;
  double lowest = 9;
  d.run(60, [&] { lowest = std::min(lowest, d.body().position.y); });
  std::printf("  lowest centre of mass %.2f m, soil balance %.2f kg of %.0f thrown\n", lowest, d.balance(), d.thrown);
  CHECK(lowest > 0.1);
  CHECK(d.finite());
  CHECK_NEAR(d.balance(), 0, 1e-3 * d.thrown);
}

TEST(soil_mass_is_conserved_by_wheels_and_floor) {
  Drive d(wet_mud([](float x, float) { return std::abs(std::abs(x) - 0.99f) < 0.3f ? -0.35f : 0.0f; }));
  d.input.throttle = 1;
  d.run(4);
  CHECK(d.state().underbody_load > 1000);
  CHECK(d.thrown > 5);
  std::printf("  thrown %.0f kg, error %.3f kg\n", d.thrown, d.balance());
  CHECK_NEAR(d.balance(), 0, 1e-3 * d.thrown + 0.05);
}

TEST(floor_strikes_rocks) {
  Drive d(gravel());
  // Taller than the clearance and narrow enough to pass between the wheels.
  d.rocks.push_back({{0, 0.2, -12}, {0.3, 0.35, 0.3}, {}});
  double impact = 0;
  d.input.throttle = 0.4f;
  d.run(5, [&] { impact = std::max<double>(impact, d.state().impact); });
  std::printf("  impact %.2f, %.1f m driven\n", impact, -d.body().position.z);
  CHECK(impact > 0.1);
  CHECK(d.finite());

  Drive resting(Ground(kGravel, 0));
  resting.rocks.push_back({{0, 0.2, 0}, {0.5, 0.5, 0.5}, {}});
  resting.truck.reset({0, 0.4, 0}, 0);
  resting.input.brake = 1;
  resting.run(5);
  CHECK(resting.state().underbody_load > 1000);
  CHECK(resting.speed() < 0.01);
}

TEST(brakes_lock_and_handbrake_turns) {
  Drive d(gravel());
  d.input.throttle = 1;
  d.run(4);
  d.input = {};
  d.input.brake = 1;
  const double v = d.speed();
  const Vec3 from = d.body().position;
  bool locked = false;
  double until = 0;
  d.run(8, [&] {
    locked = locked || (std::abs(d.state().wheel[0].omega) < 0.01f && d.speed() > 3);
    if (d.speed() > 0.1) until = d.time() - 4;
  });
  const double deceleration = v * v / 2 / length(d.body().position - from);
  std::printf("  stops from %.0f km/h in %.1f s, %.1f m/s2\n", v * 3.6, until, deceleration);
  CHECK(locked);
  CHECK_IN_RANGE(deceleration, 5, 9);

  Drive h(gravel());
  h.input.throttle = 1;
  h.run(2.5);
  h.input.throttle = 0;
  h.input.steer = 0.6f;
  h.run(0.3);
  h.input.handbrake = 1;
  h.run(1.2);
  const Vec3 v_local = conjugate(h.body().rotation) * h.body().velocity;
  const double angle = std::atan2(v_local.x, -v_local.z) / kDegree;
  std::printf("  handbrake: slides at %.0f deg\n", angle);
  CHECK(angle < -15);
}

TEST(measured_brake_stops_short_and_still_steers) {
  for (const uint8_t kind : {kGravel, kSand, kFirmMud, kWetMud}) {
    double distance[2], turned[2], sliding[2];
    for (const int measured : {0, 1}) {
      for (const bool steering : {false, true}) {
        Drive d(Ground(kind, kind == kGravel ? 0.03f : 0.4f));
        d.run(0.3);
        Body body = d.body();
        body.velocity = {0, 0, -80 / 3.6};
        d.truck.place(body);
        d.input.brake = 1;
        d.input.steer = steering ? 0.5f : 0.0f;
        d.input.measured_brake = measured != 0;
        const Vec3 from = d.body().position;
        int locked = 0, steps = 0;
        d.run(9, [&] {
          if (d.speed() < 3) return;
          ++steps;
          locked += std::abs(d.state().wheel[0].omega) * 0.46 < 0.2 * d.speed();
        });
        CHECK(d.speed() < 0.05);
        const Vec3 way = d.body().position - from;
        if (steering) turned[measured] = way.x;
        else distance[measured] = length(way), sliding[measured] = static_cast<double>(locked) / steps;
      }
    }
    std::printf("  ground %d: %.1f m locked, %.1f m measured (wheels slide %.0f %%, %.0f %%), turns %.1f m, %.1f m\n", kind,
                distance[0], distance[1], sliding[0] * 100, sliding[1] * 100, turned[0], turned[1]);
    // In deep soil a locked wheel piles up a wedge that a turning one rolls over.
    CHECK(distance[1] < (kind == kGravel ? 1.05 : 1.16) * distance[0]);
    CHECK(sliding[1] < 0.1);
    CHECK(turned[1] > turned[0] + (kind == kWetMud ? 2 : 3));
  }
}

TEST(engine_brakes_when_the_throttle_closes) {
  Drive d(gravel());
  d.run(0.3);
  Body body = d.body();
  body.velocity = {0, 0, -80 / 3.6};
  d.truck.place(body);
  d.run(3);
  const double braking = (80 / 3.6 - d.speed()) / 3 / 9.81;
  std::printf("  %.2f g\n", braking);
  CHECK_IN_RANGE(braking, 0.12, 0.22);
}

TEST(locked_differentials_share_the_speed) {
  const auto spread = [](bool lock) {
    // The left wheels stand in wet mud, the right ones on gravel.
    struct Split : Ground {
      Split() : Ground(kGravel, 0.03f) {}
      uint8_t material(float x, float) const override { return x < 0 ? kWetMud : kGravel; }
      float moisture(float x, float) const override { return x < 0 ? 0.35f : 0.06f; }
      float loose_depth(float x, float) const override { return x < 0 ? 0.2f : 0.03f; }
    };
    static const Split split;
    Tuning tuning;
    SoilField soil(materials(), split, tuning);
    soil.set_thread_count(1);
    VehicleParams params = race_truck();
    params.drivetrain.limited_slip = params.drivetrain.preload = 0;
    Vehicle truck(params, tuning);
    truck.reset({}, 0);
    DriveInput input;
    input.throttle = 0.8f;
    input.diff_lock = lock;
    double widest = 0;
    for (int i = 0; i < 480; ++i) {
      truck.step(input, soil, {}, kDt);
      if (i > 24) widest = std::max<double>(widest, std::abs(truck.state().wheel[0].omega - truck.state().wheel[1].omega));
    }
    std::printf("  %s: wheels of an axle differ by up to %.2f rad/s\n", lock ? "locked" : "open", widest);
    return widest;
  };
  CHECK(spread(true) < 0.2);
  CHECK(spread(false) > 1);
}

TEST(low_range_and_reverse) {
  Drive d(gravel());
  d.input.low_range = true;
  d.input.throttle = 1;
  d.run(1);
  CHECK(d.state().low_range);
  d.input = {};
  d.input.brake = 1;
  d.run(4);
  d.input = {};
  d.input.reverse = true;
  d.input.throttle = 0.5f;
  d.run(2);
  CHECK(d.state().gear == -1);
  CHECK(d.state().forward_speed < -3);
  CHECK(d.state().wheel[0].omega < 0);
}

TEST(engine_does_not_race_while_waiting_for_reverse) {
  Drive d(gravel());
  d.input.throttle = 1;
  d.run(4);
  CHECK(d.state().forward_speed > 15);
  d.input.reverse = true;
  float fastest = 0;
  d.run(2);
  d.run(1, [&] { fastest = std::max(fastest, d.state().rpm); });
  std::printf("  %.0f rpm at %.1f m/s\n", fastest, d.state().forward_speed);
  CHECK(d.state().gear > 0);
  CHECK(fastest < 3000);
}

TEST(same_input_gives_same_state) {
  const auto drive = [] {
    Drive d(wet_mud());
    d.input.throttle = 0.8f;
    d.input.steer = 0.3f;
    d.run(3);
    return d.body();
  };
  const Body a = drive(), b = drive();
  CHECK(a.position == b.position);
  CHECK(a.velocity == b.velocity);
  CHECK(a.rotation == b.rotation);
}

TEST(sliders_reach_the_truck) {
  Drive d(gravel());
  CHECK(d.tuning.set("vehicle.spring_kn_m", 35));
  CHECK_NEAR(d.truck.params().suspension.spring, 27000, 1);
  d.truck.apply_tuning();
  CHECK_NEAR(d.truck.params().suspension.spring, 35000, 1);
  CHECK(d.tuning.set("vehicle.floor_sink_damping", 30));
  d.truck.apply_tuning();
  CHECK_NEAR(d.truck.params().underbody.sink_damping, 30000, 1);
  CHECK(d.tuning.set("tire.lift", 0.2f));
  d.truck.apply_tuning();
  CHECK_NEAR(d.truck.params().tire.lift, 0.2, 1e-6);
}

TEST(step_is_fast_enough) {
  Drive d(wet_mud());
  d.input.throttle = 1;
  d.run(4);
  std::vector<double> spent;
  for (int i = 0; i < 960; ++i) {
    const auto start = std::chrono::steady_clock::now();
    d.truck.step(d.input, d.soil, d.rocks, kDt);
    spent.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    if (i % 4 == 0) d.soil.relax(1.0 / 60, d.body().position);
  }
  std::sort(spent.begin(), spent.end());
  std::printf("  bogged: median %.3f ms, 99th percentile %.3f ms per chassis step\n", spent[480], spent[950]);
#ifdef NDEBUG
  CHECK(spent[480] < 0.6);
#endif
}
