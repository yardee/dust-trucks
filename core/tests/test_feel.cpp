#include "test.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "dt/dt_api.h"

// Drives the test area as a host does, through the C interface only. The mud lies between z = 100 and z = 40, the
// sand between z = -5 and z = -50, and the truck starts at z = 250 facing them.
namespace {

constexpr double kDt = 1.0 / 240;
constexpr double kMudFront = 100, kMudBack = 40, kHalfTruck = 2;

struct SimDeleter {
  void operator()(dt_sim* sim) const { dt_destroy(sim); }
};

class Drive {
 public:
  dt_input input{};
  double lane = 0;

  explicit Drive(double lane = 0) : lane(lane) {
    const dt_config config{DT_DATA_DIR, "test_area", "race_truck", 1};
    sim_.reset(dt_create(&config));
    if (!sim_) throw std::runtime_error(dt_last_error());
    look();
  }

  dt_sim* sim() const { return sim_.get(); }
  const dt_frame& frame() const { return frame_; }
  double x() const { return frame_.body.pos.x; }
  double z() const { return frame_.body.pos.z; }
  double time() const { return frame_.time; }
  double kmh() const { return frame_.speed_kmh; }
  double yaw() const {
    const dt_quat q = frame_.body.rot;
    return std::atan2(2.0 * (q.x * q.z + q.w * q.y), 1 - 2.0 * (q.x * q.x + q.y * q.y));
  }
  double forward() const { return -(frame_.velocity.x * std::sin(yaw()) + frame_.velocity.z * std::cos(yaw())); }
  double upright() const {
    const dt_quat q = frame_.body.rot;
    return 1 - 2.0 * (q.x * q.x + q.z * q.z);
  }
  double slip() const { return std::max(frame_.wheel[2].slip_speed, frame_.wheel[3].slip_speed); }
  double sinkage() const {
    double deepest = 0;
    for (const dt_wheel& w : frame_.wheel) deepest = std::max<double>(deepest, w.sinkage);
    return deepest;
  }

  // Height of the lowest hub. Unlike the sinkage it does not depend on the soil heaped up beside the wheel.
  double lowest_hub() const {
    double lowest = 1e9;
    for (const dt_wheel& w : frame_.wheel) lowest = std::min<double>(lowest, w.pose.pos.y);
    return lowest;
  }

  void step() {
    const double aim = std::atan2(lane - x(), 6 + 0.5 * std::abs(forward()));
    input.steer = static_cast<float>(std::clamp(2 * (aim + yaw()), -1.0, 1.0));
    steer_by_hand();
  }
  // Leaves the steering as it is in `input`.
  void steer_by_hand() {
    dt_set_input(sim(), &input);
    dt_step(sim(), 1);
    look();
  }
  // `control` sets the pedals before every tick. Returns whether `done` became true in time.
  template <class Done, class Control>
  bool until(double seconds, Done&& done, Control&& control) {
    for (int left = static_cast<int>(std::lround(seconds / kDt)); left > 0; --left) {
      if (done()) return true;
      control();
      step();
    }
    return done();
  }
  template <class Control>
  void run(double seconds, Control&& control) {
    until(seconds, [] { return false; }, control);
  }

  void pedals(double throttle, double brake = 0) {
    input.throttle = static_cast<float>(throttle);
    input.brake = static_cast<float>(brake);
  }
  // A driver who adds throttle for as long as the truck is too slow.
  void hold_speed(double kmh) {
    const double missing = kmh / 3.6 - forward();
    if (std::abs(missing) < 3) held_ = std::clamp(held_ + 0.15 * missing * kDt, 0.0, 1.0);
    pedals(std::clamp(held_ + 0.35 * missing, 0.0, 1.0), missing < -1 ? std::clamp(-0.1 * missing, 0.0, 0.5) : 0);
  }
  // A driver who listens to the wheels and lets them slip only a little.
  void hold_slip(double metres_per_second) { pedals(std::clamp(0.06 + 0.4 * (metres_per_second - slip()), 0.0, 1.0)); }
  // Changes direction whenever the truck loses its swing.
  void rock() {
    const double swing = input.reverse ? -forward() : forward();
    since_ += kDt;
    fastest_ = std::max(fastest_, swing);
    if (since_ > 0.4 && swing < 0.2 * std::max(fastest_, 0.1)) {
      input.reverse = !input.reverse;
      since_ = fastest_ = 0;
    }
    hold_slip(0.8);
  }
  // Out of gear, so that only the ground and the air slow the truck down. The gearbox does this above 3 m/s.
  void coast() {
    input.reverse = 1;
    pedals(0);
  }

  void approach_mud(double kmh) {
    // Slow drives hurry over most of the run-up.
    if (kmh < 40) until(60, [&] { return z() < kMudFront + 35; }, [&] { hold_speed(50); });
    until(60, [&] { return z() < kMudFront + kHalfTruck; }, [&] { hold_speed(kmh); });
    CHECK_NEAR(this->kmh(), kmh, 0.07 * kmh);
  }
  bool through_mud() const { return z() < kMudBack - kHalfTruck; }

 private:
  void look() {
    if (!dt_get_frame(sim(), &frame_)) throw std::runtime_error(dt_last_error());
  }

  std::unique_ptr<dt_sim, SimDeleter> sim_;
  dt_frame frame_{};
  double held_ = 0, since_ = 0, fastest_ = 0;
};

using Pedals = std::function<void(Drive&)>;

std::string output_of(const std::string& command) {
  FILE* pipe = popen(command.c_str(), "r");
  if (!pipe) return {};
  std::string text;
  char part[256];
  while (std::fgets(part, sizeof part, pipe)) text += part;
  return pclose(pipe) == 0 ? text : std::string();
}

}  // namespace

TEST(mud_60_m_passes_when_entered_at_90_kmh) {
  const std::pair<const char*, Pedals> drivers[] = {{"holds 90 km/h", [](Drive& d) { d.hold_speed(90); }},
                                                    {"full throttle", [](Drive& d) { d.pedals(1); }},
                                                    {"half throttle", [](Drive& d) { d.pedals(0.5); }}};
  for (const double lane : {0.0, -6.0}) {
    for (const auto& [name, control] : drivers) {
      Drive d(lane);
      d.approach_mud(90);
      const double entry = d.kmh(), start = d.time();
      CHECK(d.until(10, [&] { return d.through_mud(); }, [&] { control(d); }));
      std::printf("  %s at x = %.0f: %.0f km/h in, %.0f km/h out after %.1f s\n", name, lane, entry, d.kmh(), d.time() - start);
      // It floats, but the mud must be felt.
      CHECK_IN_RANGE(d.kmh(), 60, 83);
      CHECK(std::abs(d.x() - lane) < 1.5);
    }
  }
}

TEST(mud_60_m_traps_truck_at_10_kmh) {
  const std::pair<const char*, Pedals> drivers[] = {{"holds 10 km/h", [](Drive& d) { d.hold_speed(10); }},
                                                    {"full throttle", [](Drive& d) { d.pedals(1); }}};
  for (const double lane : {0.0, -6.0, 9.0}) {
    for (const auto& [name, control] : drivers) {
      Drive d(lane);
      d.approach_mud(10);
      const bool through = d.until(20, [&] { return d.through_mud(); }, [&] { control(d); });
      const double before = d.z();
      d.run(5, [&] { control(d); });
      std::printf("  %s at x = %.0f: %.1f m into the mud, %.0f cm deep\n", name, lane, kMudFront - d.z(), 100 * d.sinkage());
      CHECK(!through && !d.through_mud());
      CHECK(std::abs(d.z() - before) < 0.5);
      // Sideways it may slide when the bank beside it comes down.
      CHECK(std::abs(d.forward()) < 1 / 3.6);
      CHECK(d.sinkage() > 0.3);
    }
  }
}

namespace {

// Drives into the mud at 10 km/h until the truck stalls and lets it sit for a moment.
Drive stalled_in_mud() {
  Drive d;
  d.approach_mud(10);
  CHECK(d.until(30, [&] { return d.kmh() < 2; }, [&] { d.hold_speed(10); }));
  d.run(1, [&] { d.pedals(0); });
  return d;
}

}  // namespace

TEST(gentle_throttle_escapes_where_full_throttle_digs_in) {
  const auto escape = [](const char* name, bool reverse, const Pedals& control) {
    Drive d = stalled_in_mud();
    const double from = d.z(), sunk = d.sinkage(), hub = d.lowest_hub(), start = d.time();
    d.input.reverse = reverse;
    // Out is where the truck came from or the far side.
    const bool out = d.until(30, [&] { return d.through_mud() || d.z() > kMudFront + kHalfTruck; }, [&] { control(d); });
    std::printf("  stalled %.1f m into the mud and %.0f cm deep; %s: moved %.1f m in %.1f s, wheels %.0f cm lower%s\n",
                kMudFront - from, 100 * sunk, name, std::abs(d.z() - from), d.time() - start, 100 * (hub - d.lowest_hub()),
                out ? ", out" : "");
    struct Result {
      double moved, deeper;
      bool out;
    };
    return Result{std::abs(d.z() - from), hub - d.lowest_hub(), out};
  };
  const Pedals full = [](Drive& d) { d.pedals(1); }, gentle = [](Drive& d) { d.hold_slip(0.8); };
  for (const bool reverse : {false, true}) {
    const auto dug = escape(reverse ? "full throttle in reverse" : "full throttle", reverse, full);
    CHECK(!dug.out && dug.moved < 1.5);
    CHECK(dug.deeper > 0.05);
  }
  CHECK(escape("gentle throttle in reverse", true, gentle).out);
}

TEST(tapping_the_key_escapes_where_holding_it_digs_in) {
  // On the keyboard the brake key backs up once the truck stands.
  const auto back_out = [](double pressed, double released) {
    Drive d = stalled_in_mud();
    d.input.digital = 1;
    const double from = d.z(), start = d.time();
    const bool out = d.until(20, [&] { return d.z() > kMudFront + kHalfTruck; }, [&] {
      d.pedals(0, std::fmod(d.time() - start, pressed + released) < pressed ? 1 : 0);
    });
    std::printf("  %.1f s pressed, %.1f s released: %.1f m in %.1f s\n", pressed, released, d.z() - from, d.time() - start);
    return out;
  };
  CHECK(!back_out(1, 0));
  CHECK(back_out(0.1, 0.3));
}

TEST(rocking_frees_a_truck_that_dug_itself_in) {
  Drive d = stalled_in_mud();
  d.run(1.5, [&] { d.pedals(1); });
  d.run(0.5, [&] { d.pedals(0); });
  const double from = d.z(), sunk = d.sinkage(), start = d.time();
  const bool free = d.until(20, [&] { return std::abs(d.z() - from) > 5; }, [&] { d.rock(); });
  std::printf("  %.0f cm deep, %.1f m in %.1f s\n", 100 * sunk, std::abs(d.z() - from), d.time() - start);
  CHECK(sunk > 0.35);
  CHECK(free);
}

TEST(rocking_with_whole_key_presses_frees_a_truck_that_spun_its_wheels) {
  // A player who holds W or S and changes over shortly after the swing has died.
  const auto rock = [](double spin, bool forward, double lane) {
    Drive d(lane);
    d.approach_mud(30);
    d.until(9, [&] { return d.z() < 78; }, [&] { d.hold_speed(30); });
    d.input.digital = 1;
    CHECK(d.until(8, [&] { return d.kmh() < 0.5; }, [&] { d.pedals(0); }));
    d.run(spin, [&] { d.pedals(1); });
    const double from = d.z(), sunk = d.sinkage(), start = d.time();
    double since = 0, fastest = 0, dead = 0;
    const bool out = d.until(35, [&] { return d.through_mud() || d.z() > kMudFront + kHalfTruck; }, [&] {
      const double swing = forward ? d.forward() : -d.forward();
      since += kDt;
      fastest = std::max(fastest, swing);
      if (since > 0.4 && swing < 0.2 * std::max(fastest, 0.1)) dead += kDt;
      if (dead > 0.15) {
        forward = !forward;
        since = fastest = dead = 0;
      }
      d.pedals(forward, !forward);
    });
    std::printf("  %.1f s of wheelspin at x = %.0f: %.0f cm deep, %.1f m in %.1f s%s\n", spin, lane, 100 * sunk,
                std::abs(d.z() - from), d.time() - start, out ? ", out" : "");
    return out;
  };
  for (const double lane : {0.0, -6.0}) {
    CHECK(rock(0.6, false, lane));
    CHECK(rock(2, false, lane));
  }
  // Without wheelspin before, but the first press digs.
  CHECK(rock(0, true, 0));
}

TEST(first_press_after_stopping_in_the_mud_gets_the_truck_out) {
  // No wheelspin before: the player rolls or brakes to a stop, lets go and holds the key to back out.
  for (const double lane : {0.0, -6.0, 9.0}) {
    for (const bool braking : {false, true}) {
      Drive d(lane);
      d.approach_mud(30);
      d.until(9, [&] { return d.z() < 78; }, [&] { d.hold_speed(30); });
      d.input.digital = 1;
      CHECK(d.until(8, [&] { return d.kmh() < 0.5; }, [&] { d.pedals(0, braking); }));
      d.run(0.3, [&] { d.pedals(0); });
      const double from = d.z(), sunk = d.sinkage(), start = d.time();
      const bool out = d.until(25, [&] { return d.z() > kMudFront + kHalfTruck; }, [&] { d.pedals(0, 1); });
      std::printf("  %s to a stop at x = %.0f: %.0f cm deep, %.1f m in %.1f s\n", braking ? "braked" : "rolled", lane,
                  100 * sunk, d.z() - from, d.time() - start);
      CHECK(out);
    }
  }
}

TEST(held_key_digs_in_when_the_truck_crawls_into_the_mud) {
  for (const double lane : {0.0, -6.0, 9.0}) {
    Drive d(lane);
    d.approach_mud(10);
    d.input.digital = 1;
    const bool through = d.until(20, [&] { return d.through_mud(); }, [&] { d.pedals(1); });
    std::printf("  W held at x = %.0f: %.1f m into the mud, %.0f cm deep\n", lane, kMudFront - d.z(), 100 * d.sinkage());
    CHECK(!through);
    CHECK(d.kmh() < 1);
    CHECK(d.sinkage() > 0.3);
  }
}

TEST(second_pass_feels_first_rut) {
  // Rolls through the mud without drive, twice from the same place with the same speed. The second time also beside
  // the old ruts, to tell their effect from that of the way there.
  struct Pass {
    double lost, sunk;
  };
  const auto coast = [](Drive& d, double lane) {
    d.lane = lane;
    d.input = {};
    d.approach_mud(50);
    d.until(5, [&] { return d.z() < kMudFront - 5; }, [&] { d.hold_speed(50); });
    const double in = d.forward(), start = d.z();
    double sunk = 0;
    int n = 0;
    d.until(10, [&] { return d.z() < start - 20; }, [&] {
      d.coast();
      sunk += d.sinkage();
      ++n;
    });
    return Pass{in * in - d.forward() * d.forward(), sunk / n};
  };
  const auto back_to_start = [](Drive& d) {
    d.input = {};
    for (int press = 0; press < 2; ++press) {
      d.input.reset = 1;
      d.step();
      d.input.reset = 0;
      d.run(0.1, [&] { d.pedals(0); });
    }
    d.run(1, [&] { d.pedals(0, 1); });
    CHECK_NEAR(d.z(), 250, 1);
  };
  Drive same;
  const Pass first = coast(same, 0);
  back_to_start(same);
  const Pass second = coast(same, 0);
  back_to_start(same);
  const Pass beside = coast(same, 6);
  std::printf("  energy lost over 20 m: %.0f J/kg on fresh mud, %.0f in the rut, %.0f beside it; sinkage %.1f, %.1f, %.1f cm\n",
              first.lost / 2, second.lost / 2, beside.lost / 2, 100 * first.sunk, 100 * second.sunk, 100 * beside.sunk);
  CHECK(second.lost < 0.85 * first.lost);
  CHECK_NEAR(beside.lost, first.lost, 0.1 * first.lost);
}

TEST(sand_drag_at_100_lower_than_at_15) {
  // Deceleration while rolling out of gear, less that of the air.
  const auto drag = [](double kmh) {
    Drive d;
    d.until(60, [&] { return d.z() < kMudBack - kHalfTruck; }, [&] { d.hold_speed(std::max(kmh, 60.0)); });
    d.until(60, [&] { return d.z() < -20; }, [&] { d.hold_speed(kmh + 1); });
    CHECK(d.frame().wheel[2].material == DT_MATERIAL_SAND);
    const double v0 = d.forward(), start = d.time();
    d.until(kmh < 50 ? 0.4 : 0.8, [&] { return d.forward() < 3.1; }, [&] { d.coast(); });
    const double v1 = d.forward(), mean = (v0 + v1) / 2;
    CHECK_NEAR(3.6 * mean, kmh, 0.1 * kmh);
    CHECK(d.z() > -48);
    const double air = 0.5 * 1.2 * 1.6 * mean * mean / 2000;
    return (v0 - v1) / (d.time() - start) - air;
  };
  const double slow = drag(15), fast = drag(100);
  std::printf("  soil drag %.3f g at 15 km/h, %.3f g at 100 km/h\n", slow / 9.81, fast / 9.81);
  CHECK(fast > 0);
  CHECK(fast < 0.9 * slow);
  CHECK(slow > 0.08 * 9.81);
}

TEST(jumps_over_the_crests_and_lands_on_its_wheels) {
  Drive d(-60);
  d.until(40, [&] { return d.z() < 180; }, [&] { d.hold_speed(40); });
  double airborne = 0, longest = 0, lowest_upright = 1, slowest = 1e9;
  d.until(40, [&] { return d.z() < -260; }, [&] {
    d.hold_speed(120);
    if (d.z() > 0) return;
    const dt_frame& f = d.frame();
    const bool flying = std::none_of(f.wheel, f.wheel + 4, [](const dt_wheel& w) { return w.contact != 0; });
    airborne = flying ? airborne + kDt : 0;
    longest = std::max(longest, airborne);
    lowest_upright = std::min(lowest_upright, d.upright());
    slowest = std::min(slowest, d.kmh());
  });
  std::printf("  in the air for up to %.2f s, upright %.3f, slowest %.0f km/h, %.1f m beside the line\n", longest,
              lowest_upright, slowest, d.x() + 60);
  CHECK(d.z() < -259);
  CHECK_IN_RANGE(longest, 0.4, 1.2);
  CHECK(lowest_upright > 0.9);
  CHECK(slowest > 90);
  CHECK(std::abs(d.x() + 60) < 2);
}

TEST(braking_to_a_stop_does_not_throw_the_truck_back) {
  struct Place {
    const char* name;
    double lane, z, most, most_on_two_wheels;
  };
  // The softer the ground and the fewer the wheels, the farther it gives way before it holds.
  for (const Place& place : {Place{"gravel", 60, 120, 0.05, 0.05}, Place{"sand", 0, -14, 0.07, 0.09},
                             Place{"wet mud", 0, 85, 0.13, 0.17}}) {
    for (const bool handbrake : {false, true}) {
      Drive d(place.lane);
      d.until(30, [&] { return d.z() < place.z; }, [&] { d.hold_speed(40); });
      d.input = {};
      d.input.digital = 1;
      d.input.brake = handbrake ? 0 : 1;
      d.input.handbrake = handbrake ? 1 : 0;
      if (!CHECK(d.until(8, [&] { return d.forward() <= 0; }, [] {}))) continue;
      const double stop = d.z();
      double back = 0, fastest = 0;
      d.run(0.5, [&] {
        back = std::max(back, d.z() - stop);
        fastest = std::max(fastest, -d.forward());
      });
      std::printf("  %s, %s: rolls back %.1f cm at up to %.2f m/s\n", place.name, handbrake ? "handbrake" : "brake key",
                  100 * back, fastest);
      CHECK(back < (handbrake ? place.most_on_two_wheels : place.most));
    }
  }
}

TEST(brake_key_held_in_a_slide_ends_at_a_stand) {
  // Once the truck is sideways or has spun round, hardly any of its speed is forward speed.
  for (const double turning : {0.5, 1.5, 10.0}) {
    Drive d(60);
    CHECK(d.until(30, [&] { return d.kmh() >= 130; }, [&] { d.pedals(1); }));
    CHECK(d.frame().wheel[0].material == DT_MATERIAL_GRAVEL);
    d.input = {};
    d.input.digital = 1;
    d.input.brake = 1;
    const double start = d.time();
    double sideways = 0, driven_at = 0;
    while (d.time() - start < 7 && d.kmh() > 1) {
      d.input.steer = d.time() - start < turning ? 1 : 0;
      d.steer_by_hand();
      sideways = std::max(sideways, d.kmh() - 3.6 * std::abs(d.forward()));
      if (d.frame().gear < 0) driven_at = std::max(driven_at, d.kmh());
    }
    std::printf("  steering for %.1f s: %.0f km/h sideways, %.1f km/h after %.1f s, reverse gear at up to %.1f km/h\n", turning,
                sideways, d.kmh(), d.time() - start, driven_at);
    CHECK(sideways > 20);
    CHECK(d.kmh() <= 1);
    CHECK(driven_at == 0);
  }
}

TEST(conformance_host_hash_equals_cpp_host_hash) {
  const auto hash_in = [](const std::string& text) {
    const size_t at = text.find("state hash ");
    return at == std::string::npos ? 0ull : std::strtoull(text.c_str() + at + std::strlen("state hash "), nullptr, 16);
  };
  const dt_config config{DT_DATA_DIR, "test_area", "race_truck", 1};
  const std::unique_ptr<dt_sim, SimDeleter> sim(dt_create(&config));
  if (!CHECK(sim != nullptr)) return;
  dt_input input{};
  input.throttle = 0.5f;
  input.steer = 0.1f;
  dt_set_input(sim.get(), &input);
  dt_step(sim.get(), 240);
  const unsigned long long own = dt_state_hash(sim.get());

  CHECK(hash_in(output_of("'" DT_BUILD_DIR "/tests/conformance' '" DT_DATA_DIR "'")) == own);
  CHECK(hash_in(output_of("'" DT_BUILD_DIR "/bin/dt_run' conformance --data '" DT_DATA_DIR "'")) == own);
}

TEST(tick_is_cheap_in_the_worst_mud) {
  // Bogged with all wheels spinning and the air full of clods. The best of three rounds, because other programs
  // may be running.
  Drive d;
  d.approach_mud(60);
  d.until(10, [&] { return d.kmh() < 1; }, [&] { d.pedals(0, 1); });
  double best_average = 1e9, best_late = 1e9;
  for (int round = 0; round < 3; ++round) {
    std::vector<double> cost;
    double sum = 0;
    d.run(4, [&] { d.pedals(1); });
    d.pedals(1);
    for (int i = 0; i < 960; ++i) {
      dt_set_input(d.sim(), &d.input);
      const auto begin = std::chrono::steady_clock::now();
      dt_step(d.sim(), 1);
      cost.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
      sum += cost.back();
    }
    std::sort(cost.begin(), cost.end());
    best_average = std::min(best_average, sum / static_cast<double>(cost.size()));
    best_late = std::min(best_late, cost[cost.size() * 99 / 100]);
  }
  std::printf("  average %.3f ms, 99 %% %.3f ms\n", best_average, best_late);
#ifdef NDEBUG
  CHECK(best_average <= 1.5);
  CHECK(best_late <= 3);
#endif
}

TEST(spinning_wheels_pile_up_no_towers) {
  for (const float steer : {0.0f, 1.0f}) {
    Drive d;
    d.until(30, [&] { return d.z() < 75; }, [&] { d.hold_speed(50); });
    d.run(3, [&] { d.pedals(0, 1); });
    const auto hold = [&](float throttle, float turned) {
      dt_input input{};
      input.throttle = throttle;
      input.steer = turned;
      dt_set_input(d.sim(), &input);
    };
    const auto highest = [&] {
      float top = -1;
      const dt_vec3 at = d.frame().body.pos;
      for (float x = at.x - 4; x < at.x + 4; x += 0.05f) {
        for (float z = at.z - 4; z < at.z + 4; z += 0.05f) top = std::max(top, dt_ground_height(d.sim(), x, z));
      }
      return top;
    };
    hold(1, steer);
    float top = 0;
    for (int i = 0; i < 24; ++i) {
      dt_step(d.sim(), 60);
      top = std::max(top, highest());
    }
    hold(0, 0);
    dt_step(d.sim(), 480);
    const float rest = highest();
    std::printf("  steering %.0f: mud up to %.2f m above the ground, %.2f m two seconds later\n", steer, top, rest);
    // Lower than the wheels are high.
    CHECK(top < 0.8);
    CHECK(rest < 0.45);
  }
}
