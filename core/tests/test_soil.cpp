#include "test.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <set>
#include <thread>
#include <utility>
#ifdef __APPLE__
#include <pthread/qos.h>
#endif

#include "base/rng.h"
#include "soil/materials.h"
#include "soil/soil_field.h"
#include "soil/worker_pool.h"

using namespace dt;

namespace {

#ifdef NDEBUG
constexpr bool kOptimised = true;
#else
constexpr bool kOptimised = false;
#endif
constexpr double kStep = 1.0 / 60;
constexpr float kCell = SoilField::kCellSize;
constexpr double kCellArea = double(kCell) * kCell;
enum : uint8_t { kSand, kWetMud, kFirmMud, kGravel };

struct Ground : TerrainSource {
  uint8_t kind = kGravel;
  float depth = 0;
  float slope = 0;

  Ground(uint8_t kind, float depth, float slope = 0) : kind(kind), depth(depth), slope(slope) {}
  float height(float x, float) const override { return slope * x; }
  uint8_t material(float, float) const override { return kind; }
  float loose_depth(float, float) const override { return depth; }
  float moisture(float, float) const override { return 0.3f; }
};

struct Patchwork : TerrainSource {
  float height(float x, float z) const override { return 0.3f * std::sin(x * 0.7f) * std::cos(z * 0.5f); }
  uint8_t material(float x, float z) const override {
    return static_cast<uint8_t>((SoilField::cell_index(x) >> 5) + (SoilField::cell_index(z) >> 6) & 3);
  }
  float loose_depth(float x, float) const override { return 0.25f + 0.05f * std::sin(x); }
  float moisture(float, float) const override { return 0.4f; }
};

struct Setup {
  Materials materials = load_materials(DT_DATA_DIR "/materials.json");
  Tuning tuning;
  SoilField field;

  explicit Setup(const TerrainSource& source) : field(materials, source, tuning) {}
  void run(double seconds, Vec3 focus = {}) {
    for (int i = 0, n = static_cast<int>(std::lround(seconds / kStep)); i < n; ++i) field.relax(kStep, focus);
  }
  bool run_until_asleep(double max_seconds, Vec3 focus = {}) {
    for (double t = 0; t < max_seconds && field.awake_tiles() > 0; t += kStep) field.relax(kStep, focus);
    return field.awake_tiles() == 0;
  }
};

// A trench along x, centred on z = centre, as a tyre leaves it when it carries the soil away.
void cut_rut(SoilField& field, float length, float centre, float width, float depth) {
  const int half = static_cast<int>(std::lround(width / kCell)) / 2;
  const int cz = SoilField::cell_index(centre);
  for (int x = SoilField::cell_index(-length / 2); x <= SoilField::cell_index(length / 2); ++x) {
    for (int z = cz - half; z <= cz + half; ++z) field.wake(x, z).loose -= depth;
  }
}

double rut_depth(const SoilField& field, float x, float centre) {
  double low = 1e9;
  for (float z = centre - 0.3f; z <= centre + 0.3f; z += kCell) low = std::min<double>(low, field.height(x, z));
  return field.height(x, centre + 3) - low;
}

uint64_t hash_region(const SoilField& field, int from, int to) {
  uint64_t hash = 14695981039346656037ULL;
  for (int z = from; z < to; ++z) {
    for (int x = from; x < to; ++x) {
      const Cell c = field.peek(x, z);
      const float values[] = {c.base, c.loose, c.moisture, c.density, c.vx, c.vz, c.water, float(c.material)};
      for (float v : values) {
        uint32_t bits;
        std::memcpy(&bits, &v, 4);
        hash = (hash ^ bits) * 1099511628211ULL;
      }
    }
  }
  return hash;
}

double net_mass(const SoilField& field) { return field.total_mass() - field.original_mass(); }

}  // namespace

TEST(materials_convert_to_si_and_name_bad_keys) {
  const Materials materials = load_materials(DT_DATA_DIR "/materials.json");
  CHECK(materials.size() == 4);
  CHECK(materials.find("wet_mud") == kWetMud);
  CHECK(materials.find("lava") == -1);
  CHECK_NEAR(materials[kSand].k, 4.5e5, 0.1);
  CHECK_NEAR(materials[kWetMud].cohesion, 3000, 0.01);
  CHECK_NEAR(materials[kSand].repose, 34 * M_PI / 180, 1e-6);
  const auto message = [](const char* text) -> std::string {
    try {
      load_materials(parse_json(text, "soil.json"));
    } catch (const std::exception& e) {
      return e.what();
    }
    return "";
  };
  const std::string missing = message(R"({"materials":[{"name":"x","k_kn":100}]})");
  CHECK(missing.find("soil.json") != std::string::npos && missing.find("materials[0].n") != std::string::npos);
  const std::string bad = message(R"({"materials":[{"name":"x","k_kn":100,"n":1,"cohesion_kpa":1,"friction_deg":30,
    "shear_k_m":0.02,"density_kg_m3":0,"repose_deg":30,"yield_pa":0,"viscosity_pa_s":0}]})");
  CHECK(bad.find("materials[0].density_kg_m3") != std::string::npos);
}

TEST(material_sliders_take_effect_when_applied) {
  Materials materials = load_materials(DT_DATA_DIR "/materials.json");
  Tuning tuning;
  materials.add_tunables(tuning);
  CHECK(tuning.set("sand.cohesion_kpa", 2));
  CHECK_NEAR(materials[kSand].cohesion, 1000, 0.01);
  materials.apply_tuning();
  CHECK_NEAR(materials[kSand].cohesion, 2000, 0.01);
}

TEST(sand_pile_settles_at_34_plus_minus_2_deg) {
  const Ground ground(kSand, 0);
  Setup s(ground);
  for (int z = -6; z <= 6; ++z) {
    for (int x = -6; x <= 6; ++x) s.field.wake(x, z).loose = 1.3f;
  }
  CHECK(s.run_until_asleep(120));
  const double top = s.field.height(0, 0);
  for (int k = 0; k < 8; ++k) {
    const float dx = std::cos(k * float(M_PI) / 4), dz = std::sin(k * float(M_PI) / 4);
    double high = 0, low = 0;
    for (double r = 0; r < 3; r += 0.002) {
      const double h = s.field.height(float(r) * dx, float(r) * dz);
      if (h > 0.75 * top) high = r;
      if (h > 0.25 * top) low = r;
    }
    CHECK_IN_RANGE(std::atan(0.5 * top / (low - high)) * 180 / M_PI, 32, 36);
  }
}

TEST(wet_mud_rut_closes_partly_and_keeps_residual_depth) {
  const Ground ground(kWetMud, 0.5f);
  for (const float depth : {0.15f, 0.2f, 0.25f}) {
    Setup s(ground);
    cut_rut(s.field, 3, 0.8f, 0.35f, depth);
    const double start = rut_depth(s.field, 0, 0.8f);
    s.run(10);
    const double early = rut_depth(s.field, 0, 0.8f) / start;
    s.run(170);
    const double late = rut_depth(s.field, 0, 0.8f) / start;
    std::printf("  rut %.0f cm: %.0f %% after 10 s, %.0f %% after 180 s\n", depth * 100, early * 100, late * 100);
    CHECK_IN_RANGE(late, 0.25, 0.70);
    CHECK(early > late + 0.05);
  }
}

// What was churned up has lost its strength, while the walls of a rut are cut into ground that has not.
TEST(heaps_of_churned_mud_fall_apart_at_once) {
  for (const uint8_t kind : {kWetMud, kFirmMud}) {
    const Ground ground(kind, 0.4f);
    Setup s(ground);
    for (int z = -1; z <= 1; ++z) {
      for (int x = -1; x <= 1; ++x) s.field.wake(x, z).loose += 1.0f;
    }
    const double mass = net_mass(s.field);
    double height[3];
    int k = 0;
    for (const double seconds : {0.5, 0.5, 2.0}) {
      s.run(seconds);
      double top = 0;
      for (int z = -40; z <= 40; ++z) {
        for (int x = -40; x <= 40; ++x) {
          const Cell c = s.field.peek(x, z);
          top = std::max<double>(top, c.base + c.loose);
        }
      }
      height[k++] = top;
    }
    std::printf("  material %d: %.2f m after 0.5 s, %.2f after 1 s, %.2f after 3 s\n", kind, height[0], height[1], height[2]);
    CHECK(height[0] < 0.5);
    CHECK(height[1] < 0.36);
    // A low bank holds together, the rest must have come down.
    CHECK(height[2] < 0.34);
    CHECK_NEAR(net_mass(s.field), mass, 1e-3 * mass);
  }
}

TEST(firm_mud_rut_unchanged_after_180_s) {
  const Ground ground(kFirmMud, 0.4f);
  Setup s(ground);
  cut_rut(s.field, 3, 0.8f, 0.35f, 0.15f);
  const uint64_t before = hash_region(s.field, -64, 64);
  s.run(180);
  CHECK(hash_region(s.field, -64, 64) == before);
}

TEST(mass_error_below_0_1_percent) {
  const Patchwork ground;
  Setup s(ground);
  Rng rng(7);
  double added = 0, moved = 0;
  for (int i = 0; i < 10000; ++i) {
    const float x = rng.range(-4, 4), z = rng.range(-4, 4);
    const float kind = rng.unit();
    if (kind < 0.4f) {
      const double kg = s.field.remove(SoilField::cell_index(x), SoilField::cell_index(z), rng.range(0, 2));
      added -= kg;
      moved += kg;
    } else if (kind < 0.8f) {
      const double kg = rng.range(0, 1.5f);
      s.field.deposit(x, z, kg, static_cast<uint8_t>(rng.next() & 3), rng.unit());
      added += kg;
      moved += kg;
    } else {
      if (kind < 0.85f) {
        Cell& c = s.field.wake(SoilField::cell_index(x), SoilField::cell_index(z));
        c.vx = rng.range(-3, 3);
        c.vz = rng.range(-3, 3);
      }
      s.field.relax(kStep, {x, 0, z});
    }
  }
  std::printf("  moved %.0f kg, error %.5f %%\n", moved, 100 * std::abs(net_mass(s.field) - added) / moved);
  CHECK_NEAR(net_mass(s.field), added, moved * 0.001);
  s.run(60);
  CHECK_NEAR(net_mass(s.field), added, moved * 0.001);
  for (int z = -90; z < 90; ++z) {
    for (int x = -90; x < 90; ++x) {
      const Cell c = s.field.peek(x, z);
      if (!(c.loose >= 0 && c.density > 500 && c.density < 3000 && c.moisture >= 0 && c.moisture <= 1.0001f)) {
        CHECK(!"cell out of range");
        return;
      }
    }
  }
}

TEST(remove_takes_only_what_is_there) {
  const Ground ground(kSand, 0.1f);
  Setup s(ground);
  const double available = 0.1 * 1600 * kCellArea;
  CHECK_NEAR(s.field.remove(3, 3, 0.1), 0.1, 1e-5);
  CHECK_NEAR(s.field.remove(3, 3, 100), available - 0.1, 1e-5);
  CHECK(s.field.peek(3, 3).loose == 0);
  CHECK(s.field.remove(3, 3, 1) == 0);
  CHECK(s.field.remove(4, 4, -1) == 0);
}

TEST(pushed_soil_moves_downstream_and_stops) {
  const Ground ground(kWetMud, 0.3f);
  Setup s(ground);
  for (int z = 28; z < 36; ++z) {
    for (int x = 28; x < 36; ++x) s.field.wake(x, z).vx = 1.5f;
  }
  s.run(3);
  CHECK(s.field.height(40 * kCell, 32 * kCell) > 0.003f);
  CHECK(s.field.height(27 * kCell, 32 * kCell) < -0.003f);
  CHECK_NEAR(net_mass(s.field), 0, 0.01);
  CHECK(s.field.peek(32, 32).vx == 0);
}

TEST(closure_same_when_tile_slept) {
  const Ground ground(kWetMud, 0.5f);
  const Vec3 away{60, 0, 60};
  // Centred on a tile border, so the closing mud has to cross between tiles.
  const float centre = 1.6f;
  Setup watched(ground);
  cut_rut(watched.field, 6, centre, 0.35f, 0.2f);
  const double start = rut_depth(watched.field, 0, centre);
  watched.run(10);
  const double at_sleep = rut_depth(watched.field, 0, centre);
  watched.run(110);
  const double expected = rut_depth(watched.field, 0, centre);

  for (const bool touched : {false, true}) {
    Setup s(ground);
    cut_rut(s.field, 6, centre, 0.35f, 0.2f);
    s.run(10);
    s.tuning.set("soil.max_awake_tiles", 0);
    for (int i = 0; i < 400; ++i) s.field.wake(1200 + (i % 20) * 32, 1200 + (i / 20) * 32).loose -= 0.2f;
    s.run(1, away);
    CHECK(!s.field.is_awake(0, SoilField::cell_index(centre)));
    CHECK_NEAR(rut_depth(s.field, 0, centre), at_sleep, 0.01);
    if (touched) {
      s.run(109, away);
      s.field.wake(0, SoilField::cell_index(centre));
    } else {
      s.run(106, away);
      s.tuning.set("soil.max_awake_tiles", 600);
      s.run(3);
    }
    const double actual = rut_depth(s.field, 0, centre);
    std::printf("  start %.4f, at sleep %.4f, watched %.4f, slept %.4f\n", start, at_sleep, expected, actual);
    CHECK_NEAR(actual, expected, 0.1 * expected);
    CHECK_NEAR(start - actual, start - expected, 0.1 * (start - expected));
  }
}

TEST(catch_up_moves_the_soil_as_waking_does) {
  const Ground ground(kWetMud, 0.5f);
  const float centre = 1.6f;
  double depth[2];
  for (const bool wake : {true, false}) {
    Setup s(ground);
    cut_rut(s.field, 6, centre, 0.35f, 0.2f);
    s.tuning.set("soil.max_awake_tiles", 0);
    for (int i = 0; i < 400; ++i) s.field.wake(1200 + (i % 20) * 32, 1200 + (i / 20) * 32).loose -= 0.2f;
    s.run(20, {60, 0, 60});
    const int cz = SoilField::cell_index(centre);
    if (!CHECK(!s.field.is_awake(0, cz))) return;
    const double mass = net_mass(s.field), before = rut_depth(s.field, 0, centre);
    s.field.catch_up(20, 20, 1);
    CHECK(rut_depth(s.field, 0, centre) == before);
    if (wake) s.field.wake(0, cz);
    else s.field.catch_up(0, centre, 0.3f);
    depth[wake] = rut_depth(s.field, 0, centre);
    std::printf("  asleep %.4f m, caught up %.4f m\n", before, depth[wake]);
    CHECK(depth[wake] < before - 0.01);
    CHECK_NEAR(net_mass(s.field), mass, 0.01);
    // Nothing is left over that a later write could trigger.
    const Cell copy = s.field.peek(0, cz);
    CHECK(s.field.wake(0, cz).loose == copy.loose);
  }
  CHECK_NEAR(depth[0], depth[1], 0.002);
}

TEST(unchanged_tiles_are_not_stored) {
  const Patchwork ground;
  Setup s(ground);
  CHECK(s.field.stored_bytes() == 0);
  for (int i = -200; i < 200; i += 10) s.field.wake(i, i / 2);
  CHECK(s.field.stored_bytes() > 0);
  CHECK(s.run_until_asleep(5));
  CHECK(s.field.stored_bytes() == 0);
  s.field.wake(5, 5).loose -= 0.01f;
  CHECK(s.run_until_asleep(5));
  CHECK(s.field.stored_bytes() > 0 && s.field.stored_bytes() < 1000);
}

TEST(steep_untouched_ground_stays_put) {
  const Ground ground(kSand, 0.3f, 1.2f);
  Setup s(ground);
  s.field.wake(0, 0);
  s.run(2);
  CHECK(s.field.awake_tiles() == 0);
  CHECK(s.field.stored_bytes() == 0);
}

TEST(result_independent_of_thread_count) {
  uint64_t expected = 0;
  const Patchwork ground;
  for (const int threads : {1, 2, 8}) {
    Setup s(ground);
    s.field.set_thread_count(threads);
    s.tuning.set("soil.max_awake_tiles", 60);
    Rng rng(3);
    for (int step = 0; step < 900; ++step) {
      const float t = step * 0.02f;
      for (int k = 0; k < 6 && step < 700; ++k) {
        const float x = t + rng.range(-1, 1), z = rng.range(-6, 6);
        const double kg = s.field.remove(SoilField::cell_index(x), SoilField::cell_index(z), 1);
        s.field.deposit(x + 0.4f, z, kg, s.field.peek(SoilField::cell_index(x), SoilField::cell_index(z)).material, 0.5f);
        s.field.wake(SoilField::cell_index(x), SoilField::cell_index(z)).vz = 1;
      }
      s.field.relax(kStep, {t, 0, 0});
    }
    const uint64_t hash = hash_region(s.field, -200, 600);
    if (threads == 1) expected = hash;
    CHECK(hash == expected);
  }
}

TEST(workers_run_every_index_once_and_phases_in_order) {
  constexpr int kCount = 101;
  WorkerPool pool(6);
  for (int job = 0; job < 3000; ++job) {
    std::array<std::atomic<int>, kCount> first{}, second{};
    std::atomic<int> early{0};
    pool.run(kCount, 2, [&](int phase, int i) {
      if (phase == 0) {
        first[static_cast<size_t>(i)]++;
      } else {
        for (const std::atomic<int>& n : first) early += n != 1;
        second[static_cast<size_t>(i)]++;
      }
    });
    const auto once = [](const std::atomic<int>& n) { return n == 1; };
    if (!CHECK(early == 0 && std::all_of(second.begin(), second.end(), once))) return;
  }
}

#ifdef __APPLE__
TEST(workers_are_as_urgent_as_their_caller) {
  // Otherwise other programs may push a worker aside while the simulation waits for it.
  WorkerPool pool(4);
  const auto others = [&](qos_class_t expected) {
    std::atomic<int> wrong{0}, seen{0};
    const std::thread::id caller = std::this_thread::get_id();
    for (int job = 0; job < 50; ++job) {
      pool.run(64, 1, [&](int, int) {
        std::this_thread::sleep_for(std::chrono::microseconds(5));
        if (std::this_thread::get_id() == caller) return;
        ++seen;
        wrong += qos_class_self() != expected;
      });
    }
    CHECK(seen > 0);
    CHECK(wrong == 0);
  };
  // The game starts the pool from one thread and then uses it from another.
  for (const qos_class_t urgency : {QOS_CLASS_UTILITY, QOS_CLASS_USER_INTERACTIVE}) {
    std::thread([&] {
      pthread_set_qos_class_self_np(urgency, 0);
      others(urgency);
    }).join();
  }
}
#endif

TEST(sleeping_tiles_respect_memory_limit) {
  const Ground ground(kFirmMud, 0.4f);
  Setup s(ground);
  CHECK(s.tuning.set("soil.memory_mb", 0));
  float limit_mb = 0;
  for (int i = 0; i < s.tuning.count(); ++i) {
    if (s.tuning.at(i).id == "soil.memory_mb") limit_mb = s.tuning.at(i).value;
  }
  const size_t limit = static_cast<size_t>(limit_mb * 1024 * 1024);
  double removed = 0;
  size_t peak = 0;
  int next = 0;
  constexpr int kSide = 64;
  // Every cell of the tile changes, which is the worst case for storage.
  while (next < kSide * kSide) {
    for (int k = 0; k < 64 && next < kSide * kSide; ++k, ++next) {
      const int tx = next % kSide, tz = next / kSide;
      for (int c = 0; c < 1024; ++c) removed += s.field.remove(tx * 32 + (c & 31), tz * 32 + (c >> 5), 0.05 + 0.0001 * (c & 7));
    }
    s.run(1, {next % kSide * 1.6, 0, next / kSide * 1.6});
    peak = std::max(peak, s.field.stored_bytes());
  }
  CHECK(s.run_until_asleep(30));
  std::printf("  limit %.0f MB, peak %.1f MB\n", limit_mb, peak / 1048576.0);
  CHECK(peak <= limit);
  CHECK(peak > limit / 2);
  CHECK_NEAR(net_mass(s.field), -removed, removed * 0.001);
  // The oldest rut is coarser but still there, the newest is exact.
  CHECK_NEAR(s.field.height(0.8f, 0.8f), -0.05 / (1750 * kCellArea), 0.002);
  const int last = (kSide - 1) * 32 + 8;
  CHECK_NEAR(s.field.height(last * kCell, last * kCell), -0.05 / (1750 * kCellArea), 1e-4);
}

TEST(changed_tiles_are_reported_once_per_change) {
  const Ground ground(kFirmMud, 0.4f);
  Setup s(ground);
  const auto changed = [&](uint32_t since) {
    std::set<std::pair<int, int>> tiles;
    s.field.for_each_changed(since, [&](const ChangedTile& t) {
      tiles.insert({t.tx, t.tz});
      for (int z = 0; z < 32; ++z) {
        for (int x = 0; x < 32; ++x) {
          if (t.cells[z * 32 + x].loose != s.field.peek(t.tx * 32 + x, t.tz * 32 + z).loose) {
            CHECK(!"cells differ from peek");
            return;
          }
        }
      }
    });
    return tiles;
  };
  s.field.wake(40, -1).loose -= 0.05f;
  s.field.relax(kStep, {});
  CHECK(changed(0) == std::set<std::pair<int, int>>{{1, -1}});
  const uint32_t seen = s.field.version();
  s.field.wake(-1, 0).loose -= 0.05f;
  s.run(3);
  CHECK(changed(seen) == std::set<std::pair<int, int>>{{-1, 0}});
  CHECK(changed(0).size() == 2);
  CHECK(changed(s.field.version()).empty());
}

TEST(soil_is_fast_enough) {
  const Ground ground(kWetMud, 0.5f);
  Setup s(ground);
  constexpr int kSide = 20;
  for (int t = 0; t < kSide; ++t) {
    for (int z = 6; z < 14; ++z) {
      for (int x = 0; x < kSide * 32; ++x) s.field.wake(x, t * 32 + z).loose -= 0.2f;
    }
  }
  const Vec3 focus{16, 0, 16};
  s.tuning.set("soil.near_radius", 30);
  s.run(0.5, focus);
  using Clock = std::chrono::steady_clock;
  const auto ms = [](Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); };
  for (const int threads : {1, 6}) {
    s.field.set_thread_count(threads);
    s.field.relax(kStep, focus);
    // The best of three rounds, so that other work on the machine does not fail the test.
    double median = 1e9, slowest = 1e9;
    for (int round = 0; round < 3; ++round) {
      std::vector<double> times;
      for (int i = 0; i < 100; ++i) {
        const auto start = Clock::now();
        s.field.relax(kStep, focus);
        times.push_back(ms(Clock::now() - start));
      }
      std::sort(times.begin(), times.end());
      median = std::min(median, times[50]);
      slowest = std::min(slowest, times[98]);
    }
    std::printf("  relax %d flowing tiles, %d threads: median %.3f ms, 99 %% %.3f ms\n", s.field.awake_tiles(), threads,
                median, slowest);
    CHECK(s.field.awake_tiles() >= 390);
    if (kOptimised && threads > 1) CHECK(median < 1);
  }

  double sum = 0;
  const auto start = Clock::now();
  constexpr int kSubsteps = 960;
  for (int step = 0; step < kSubsteps; ++step) {
    for (int wheel = 0; wheel < 4; ++wheel) {
      const int cx = 40 + step / 4 + (wheel & 1) * 59, cz = 40 + (wheel >> 1) * 40;
      for (int z = 0; z < 8; ++z) {
        for (int x = 0; x < 18; ++x) {
          sum += s.field.peek(cx + x, cz + z).loose;
          s.field.wake(cx + x, cz + z).loose -= 1e-6f;
        }
      }
      for (int k = 0; k < 16; ++k) sum += s.field.height((cx + k) * kCell + 0.01f, cz * kCell + 0.02f);
    }
  }
  const double access = ms(Clock::now() - start);
  std::printf("  one second of tyre access, 4 wheels x 960 Hz x 144 cells: %.2f ms (%.0f)\n", access, sum);
  if (kOptimised) CHECK(access < 50);
}
