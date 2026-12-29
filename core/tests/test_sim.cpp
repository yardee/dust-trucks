#include "test.h"

#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "base/json.h"
#include "base/rng.h"
#include "dt/dt_api.h"
#include "sim/pacer.h"
#include "sim/session.h"
#include "soil/soil_field.h"
#include "world/world.h"

using namespace dt;
namespace fs = std::filesystem;

namespace {

struct TempDir {
  fs::path dir;
  TempDir() {
    static int count = 0;
    dir = fs::temp_directory_path() / ("dt_sim_" + std::to_string(getpid()) + "_" + std::to_string(count++));
    fs::remove_all(dir);
    fs::create_directories(dir);
  }
  ~TempDir() { fs::remove_all(dir); }
  std::string path(const char* name) const { return (dir / name).string(); }
};

struct SimDeleter {
  void operator()(dt_sim* sim) const { dt_destroy(sim); }
};
using SimPtr = std::unique_ptr<dt_sim, SimDeleter>;

SimPtr create(uint32_t seed = 1) {
  const dt_config config{DT_DATA_DIR, "test_area", "race_truck", seed};
  SimPtr sim(dt_create(&config));
  if (!CHECK(sim != nullptr)) throw std::runtime_error(dt_last_error());
  return sim;
}

dt_input pedals(float throttle, float steer = 0, float brake = 0) {
  dt_input input{};
  input.throttle = throttle;
  input.steer = steer;
  input.brake = brake;
  return input;
}

dt_frame frame_of(dt_sim* sim) {
  dt_frame frame{};
  CHECK(dt_get_frame(sim, &frame) == 1);
  return frame;
}

const SimConfig kConfig{DT_DATA_DIR, "test_area", "race_truck", 1};

// Restless driving: into the field at speed, wheelspin, reverse, wild steering and a return to the start every 40 s.
struct Driver {
  Rng rng{42};
  dt_input input{};
  int left = 0;

  const dt_input& next(uint64_t tick) {
    const uint64_t phase = tick % (40 * 240);
    input.reset = tick > 9000 && (phase == 0 || phase == 20);
    input.next_camera = phase == 3000;
    if (phase < 7 * 240) {
      input = {.throttle = 1, .digital = 0, .reset = input.reset};
      left = 0;
    } else if (--left <= 0) {
      left = 60 + static_cast<int>(rng.unit() * 500);
      input.digital = rng.unit() < 0.5f;
      input.throttle = rng.unit() < 0.7f ? 1.0f : 0.3f * rng.unit();
      input.brake = rng.unit() < 0.15f;
      input.steer = rng.range(-1, 1);
      input.handbrake = rng.unit() < 0.1f;
      input.reverse = rng.unit() < 0.25f;
      input.diff_lock = rng.unit() < 0.3f;
      input.low_range = rng.unit() < 0.2f;
    }
    return input;
  }
};

// Copies the shipped data so that a test can change it.
struct TempData : TempDir {
  TempData() { fs::copy(DT_DATA_DIR, dir, fs::copy_options::recursive | fs::copy_options::overwrite_existing); }
  static std::string read(const std::string& path) {
    std::ifstream file(path);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
  }
  static void write(const std::string& path, const std::string& text) { std::ofstream(path) << text; }
};

struct Tile {
  dt_tile info;
  std::vector<float> height;
  std::vector<uint8_t> surface;
};
using TileMap = std::map<std::tuple<int, int, int>, Tile>;  // lod, tx, tz

double tile_distance(const dt_tile& t, dt_vec3 viewer) {
  const double size = 1.6 * (1 << t.lod), x = t.tx * size, z = t.tz * size;
  const double dx = std::max({x - viewer.x, viewer.x - x - size, 0.0}), dz = std::max({z - viewer.z, viewer.z - z - size, 0.0});
  return std::hypot(dx, dz);
}

int take_all(dt_sim* sim, dt_vec3 viewer, TileMap& tiles, int per_call = 200) {
  std::vector<dt_tile> out(static_cast<size_t>(per_call));
  int sum = 0;
  while (const int count = dt_take_tiles(sim, viewer, out.data(), per_call)) {
    for (int i = 0; i < count; ++i) {
      const dt_tile& t = out[static_cast<size_t>(i)];
      tiles[{t.lod, t.tx, t.tz}] = {t, {t.height, t.height + 33 * 33}, {t.surface, t.surface + 33 * 33 * 4}};
    }
    sum += count;
  }
  return sum;
}

void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

}  // namespace

TEST(recording_through_the_c_interface_gives_the_same_hash) {
  const TempDir temp;
  const std::string path = temp.path("drive.rec");
  const SimPtr sim = create();
  const dt_input forward = pedals(0.8f, 0.05f), slower = pedals(0.2f, -0.3f);
  dt_set_input(sim.get(), &forward);
  dt_step(sim.get(), 100);
  const uint64_t at_start = dt_state_hash(sim.get());
  CHECK(dt_record(sim.get(), path.c_str()) == 1);
  dt_step(sim.get(), 200);
  dt_set_input(sim.get(), &slower);
  CHECK(dt_set_tunable(sim.get(), "vehicle.spring_kn_m", 40) == 1);
  dt_step(sim.get(), 150);
  const uint64_t at_end = dt_state_hash(sim.get());
  CHECK(dt_record(sim.get(), nullptr) == 1);
  CHECK(at_start != at_end);

  for (dt_sim* player : {sim.get(), create(7).release()}) {
    if (!CHECK(dt_replay(player, path.c_str()) == 1)) std::printf("  %s\n", dt_last_error());
    CHECK(dt_state_hash(player) == at_start);
    CHECK(frame_of(player).tick == 100);
    // Ignored as long as the recording plays.
    const dt_input other = pedals(0, 1, 1);
    dt_set_input(player, &other);
    CHECK(dt_set_tunable(player, "vehicle.spring_kn_m", 90) == 0);
    dt_step(player, 350);
    CHECK(dt_state_hash(player) == at_end);
    CHECK(dt_set_tunable(player, "vehicle.spring_kn_m", 90) == 1);
    if (player != sim.get()) dt_destroy(player);
  }
}

TEST(different_input_gives_a_different_hash) {
  uint64_t hashes[3];
  const dt_input inputs[] = {pedals(0.5f), pedals(0.5f), pedals(0.5f, 0.1f)};
  for (int i = 0; i < 3; ++i) {
    const SimPtr sim = create();
    dt_set_input(sim.get(), &inputs[i]);
    dt_step(sim.get(), 240);
    hashes[i] = dt_state_hash(sim.get());
  }
  CHECK(hashes[0] == hashes[1]);
  CHECK(hashes[0] != hashes[2]);
}

TEST(null_and_nonsense_arguments_are_refused) {
  dt_stop(nullptr);
  dt_step(nullptr, 5);
  dt_destroy(nullptr);
  dt_set_input(nullptr, nullptr);
  CHECK(dt_start(nullptr) == 0 && *dt_last_error());
  dt_frame frame;
  dt_tile tile;
  dt_clod clod;
  dt_spray spray;
  dt_rock rock;
  dt_tunable tunable;
  CHECK(dt_get_frame(nullptr, &frame) == 0);
  CHECK(dt_take_tiles(nullptr, {}, &tile, 1) == 0);
  CHECK(dt_get_clods(nullptr, &clod, 1) == 0);
  CHECK(dt_get_spray(nullptr, &spray, 1) == 0);
  CHECK(dt_get_rocks(nullptr, &rock, 1) == 0);
  CHECK(dt_ground_height(nullptr, 0, 0) == 0);
  CHECK(dt_tunable_count(nullptr) == 0);
  CHECK(dt_get_tunable(nullptr, 0, &tunable) == 0);
  CHECK(dt_set_tunable(nullptr, "sand.n", 1) == 0);
  CHECK(dt_record(nullptr, "x") == 0);
  CHECK(dt_replay(nullptr, "x") == 0);
  CHECK(dt_state_hash(nullptr) == 0);
  float sound[4] = {9, 9, 9, 9};
  dt_render_audio(nullptr, sound, 2, 48000);
  CHECK(sound[0] == 0 && sound[3] == 0);

  const SimPtr owner = create();
  dt_sim* sim = owner.get();
  const uint64_t hash = dt_state_hash(sim);
  dt_set_input(sim, nullptr);
  dt_step(sim, -5);
  dt_step(sim, 0);
  CHECK(dt_get_frame(sim, nullptr) == 0 && *dt_last_error());
  CHECK(dt_take_tiles(sim, {}, nullptr, 8) == 0);
  CHECK(dt_take_tiles(sim, {}, &tile, -1) == 0);
  CHECK(dt_take_tiles(sim, {NAN, 0, INFINITY}, &tile, 1) == 0);
  CHECK(dt_get_clods(sim, nullptr, 8) == 0);
  CHECK(dt_get_spray(sim, nullptr, 8) == 0);
  CHECK(dt_get_rocks(sim, nullptr, 8) == 0);
  CHECK(dt_get_rocks(sim, &rock, -3) == 0);
  CHECK(std::isfinite(dt_ground_height(sim, NAN, 0)));
  CHECK(std::isfinite(dt_ground_height(sim, 1e30f, -1e30f)));
  CHECK(dt_get_tunable(sim, 0, nullptr) == 0);
  CHECK(dt_get_tunable(sim, -1, &tunable) == 0);
  CHECK(dt_set_tunable(sim, nullptr, 1) == 0 && *dt_last_error());
  CHECK(dt_set_tunable(sim, "sand.n", NAN) == 0);
  CHECK(dt_replay(sim, nullptr) == 0 && *dt_last_error());
  CHECK(dt_replay(sim, "/no/such/file.rec") == 0);
  CHECK(std::string(dt_last_error()).find("/no/such/file.rec") != std::string::npos);
  CHECK(dt_record(sim, "/no/such/dir/file.rec") == 0);
  CHECK(std::string(dt_last_error()).find("/no/such/dir/file.rec") != std::string::npos);
  dt_render_audio(sim, nullptr, 100, 48000);
  dt_render_audio(sim, sound, -4, 48000);
  dt_render_audio(sim, sound, 2, 0);
  CHECK(std::isfinite(sound[0]));
  CHECK(dt_state_hash(sim) == hash);

  dt_input wild = pedals(NAN, INFINITY, -8);
  wild.handbrake = NAN;
  wild.look_x = NAN;
  wild.look_y = INFINITY;
  dt_set_input(sim, &wild);
  dt_step(sim, 100);
  frame = frame_of(sim);
  CHECK(std::isfinite(frame.body.pos.y) && std::isfinite(frame.camera.pos.y) && std::isfinite(frame.camera.rot.w));
}

TEST(runs_in_real_time_on_its_own_thread) {
  const SimPtr sim = create();
  const dt_input input = pedals(1);
  CHECK(dt_start(sim.get()) == 1);
  CHECK(dt_start(sim.get()) == 1);
  const auto begin = std::chrono::steady_clock::now();
  const uint64_t first = frame_of(sim.get()).tick;
  std::vector<dt_frame> frames;
  std::vector<dt_tile> tiles(64);
  std::vector<dt_clod> clods(6000);
  bool quiet = true;
  std::atomic<bool> playing{true};
  std::thread audio([&] {
    std::vector<float> samples(2 * 256);
    while (playing) {
      dt_render_audio(sim.get(), samples.data(), 256, 48000);
      for (const float s : samples) quiet &= std::abs(s) < 1e-3f;
      sleep_ms(3);
    }
  });
  while (std::chrono::steady_clock::now() - begin < std::chrono::milliseconds(700)) {
    dt_set_input(sim.get(), &input);
    frames.push_back(frame_of(sim.get()));
    dt_take_tiles(sim.get(), frames.back().camera.pos, tiles.data(), 64);
    dt_get_clods(sim.get(), clods.data(), 6000);
    dt_step(sim.get(), 10000);
    CHECK(dt_replay(sim.get(), "x") == 0);
    if (frames.size() == 20) CHECK(dt_state_hash(sim.get()) != 0);
    CHECK(std::isfinite(dt_ground_height(sim.get(), frames.back().body.pos.x, frames.back().body.pos.z)));
    sleep_ms(5);
  }
  playing = false;
  audio.join();
  dt_stop(sim.get());
  const dt_frame last = frame_of(sim.get());
  const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
  std::printf("  %llu ticks in %.3f s, %zu frames\n", (unsigned long long)(last.tick - first), elapsed, frames.size());
  CHECK_IN_RANGE(static_cast<double>(last.tick - first) / 240, 0.8 * elapsed, elapsed + 0.02);
  CHECK(last.speed_kmh > 5);
  CHECK(!quiet);
  for (size_t i = 1; i < frames.size(); ++i) CHECK(frames[i].time >= frames[i - 1].time);
  const uint64_t stopped = last.tick;
  sleep_ms(30);
  CHECK(frame_of(sim.get()).tick == stopped);
  dt_step(sim.get(), 3);
  CHECK(frame_of(sim.get()).tick == stopped + 3);
}

TEST(one_touch_catches_up_only_a_little) {
  struct Mud : TerrainSource {
    uint8_t material(float, float) const override { return DT_MATERIAL_WET_MUD; }
    float loose_depth(float, float) const override { return 0.5f; }
    float moisture(float, float) const override { return 0.35f; }
  } ground;
  const Materials materials = load_materials(DT_DATA_DIR "/materials.json");
  constexpr int kRut = 32;
  const auto depth = [](const SoilField& soil) { return soil.height(0, 4) - soil.height(0, kRut * 0.05f); };
  double watched = 0;
  for (const bool sleeps : {false, true}) {
    Tuning tuning;
    SoilField soil(materials, ground, tuning);
    for (int x = -60; x <= 60; ++x) {
      for (int z = kRut - 3; z <= kRut + 3; ++z) soil.wake(x, z).loose -= 0.2f;
    }
    if (sleeps) tuning.set("soil.max_awake_tiles", 32);
    // Tiles that are touched all the time leave no room for the rut.
    for (int i = 0; i < 120 * 60; ++i) {
      for (int k = 0; sleeps && k < 40; ++k) soil.wake(2000 + 64 * k, 2000);
      soil.relax(1.0 / 60, sleeps ? Vec3{100, 0, 100} : Vec3{});
    }
    if (!sleeps) {
      watched = depth(soil);
      continue;
    }
    if (!CHECK(!soil.is_awake(0, kRut))) return;
    const double asleep = depth(soil), mass = soil.total_mass() - soil.original_mass();
    // Without the time other programs take from this thread.
    const auto worked = [] {
      std::timespec t{};
      clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
      return 1e3 * static_cast<double>(t.tv_sec) + 1e-6 * static_cast<double>(t.tv_nsec);
    };
    const double begin = worked();
    soil.catch_up(0, kRut * 0.05f, 0.3f);
    const double cost = worked() - begin;
    const double touched = depth(soil);
    const float before = soil.peek(0, kRut).loose;
    CHECK(soil.wake(0, kRut).loose == before);
    soil.catch_up(0, kRut * 0.05f, 0.3f);
    CHECK(soil.peek(0, kRut).loose == before);
    tuning.set("soil.max_awake_tiles", 600);
    for (int i = 0; i < 4 * 60; ++i) soil.relax(1.0 / 60, {});
    std::printf("  asleep %.4f, touched %.4f in %.2f ms, 4 s later %.4f, watched %.4f\n", asleep, touched, cost,
                depth(soil), watched);
    CHECK(touched < asleep - 0.005);
    CHECK(touched > depth(soil) + 0.005);
    CHECK_NEAR(depth(soil), watched, 0.1 * watched);
    CHECK_NEAR(soil.total_mass() - soil.original_mass(), mass, 0.01);
#ifdef NDEBUG
    CHECK(cost < 1.5);
#endif
  }
}

TEST(a_short_press_between_two_ticks_counts) {
  const SimPtr sim = create();
  dt_step(sim.get(), 120);
  const float before = frame_of(sim.get()).camera.pos.z;
  dt_input press{};
  press.next_camera = 1;
  dt_set_input(sim.get(), &press);
  const dt_input none{};
  dt_set_input(sim.get(), &none);
  dt_step(sim.get(), 1);
  CHECK(std::abs(frame_of(sim.get()).camera.pos.z - before) > 2);
}

TEST(test_area_holds_what_the_plan_asks_for) {
  const Materials materials = load_materials(DT_DATA_DIR "/materials.json");
  const World world = load_world(DT_DATA_DIR "/worlds/test_area.json", materials, 1);
  double length[DT_MATERIAL_COUNT] = {};
  float first_mud = -1e9f;
  for (float z = 449.95f; z > -450; z -= 0.1f) {
    const uint8_t kind = world.material(0, z);
    length[kind] += 0.1;
    if (kind == DT_MATERIAL_WET_MUD) first_mud = std::max(first_mud, z);
  }
  CHECK_NEAR(length[DT_MATERIAL_WET_MUD], 60, 0.2);
  CHECK_NEAR(length[DT_MATERIAL_FIRM_MUD], 45, 0.2);
  CHECK_NEAR(length[DT_MATERIAL_SAND], 45, 0.2);
  CHECK_NEAR(world.start().z - first_mud, 150, 0.2);
  CHECK_NEAR(world.loose_depth(0, first_mud - 30), 0.5, 1e-6);
  CHECK(world.material(14.9f, first_mud - 30) == DT_MATERIAL_WET_MUD);
  CHECK(world.material(15.1f, first_mud - 30) == DT_MATERIAL_GRAVEL);
  CHECK(world.material(-14.9f, first_mud - 30) == DT_MATERIAL_WET_MUD);

  // The straight is flat; the lane of the loop has less loose gravel than the ground beside it.
  double steepest = 0;
  for (float z = -300; z < 300; z += 0.25f) {
    steepest = std::max<double>(steepest, std::abs(world.height(60, z + 0.25f) - world.height(60, z)) / 0.25);
    CHECK(world.loose_depth(60, z) < 0.016f);
  }
  CHECK(steepest < 0.03);
  CHECK_NEAR(world.loose_depth(0, 360), 0.015, 1e-6);
  CHECK_NEAR(world.loose_depth(80, 0), 0.04, 1e-6);

  CHECK(world.rocks().size() >= 40);
  double smallest = 1e9, largest = 0;
  for (const Rock& rock : world.rocks()) {
    const double size = 2 * std::max({rock.radii.x, rock.radii.y, rock.radii.z});
    smallest = std::min(smallest, size);
    largest = std::max(largest, size);
    CHECK(std::abs(rock.pos.x) < 15 && rock.pos.z < -50 && rock.pos.z > -100);
    const double ground = world.height(static_cast<float>(rock.pos.x), static_cast<float>(rock.pos.z));
    CHECK(rock.pos.y + rock.radii.y > ground + 0.02 && rock.pos.y - rock.radii.y < ground);
  }
  CHECK_NEAR(smallest, 0.1, 1e-3);
  CHECK_NEAR(largest, 0.6, 1e-3);
  for (const float far : {500.0f, 5000.0f, 1e6f}) {
    CHECK(world.height(far, 0) == 0 && world.loose_depth(0, far) == 0 && world.material(far, far) == DT_MATERIAL_GRAVEL);
  }
}

TEST(every_key_of_the_data_files_is_checked) {
  const TempData data;
  const dt_config config{data.dir.c_str(), "test_area", "race_truck", 1};
  int keys = 0;
  for (const char* file : {"worlds/test_area.json", "materials.json", "vehicles/race_truck.json"}) {
    const std::string path = data.path(file), original = data.read(path);
    for (size_t at = original.find('"'); at != std::string::npos;) {
      const size_t end = original.find('"', at + 1);
      const std::string key = original.substr(at + 1, end - at - 1);
      const size_t next = original.find('"', end + 1);
      if (original[end + 1] == ':') {
        ++keys;
        std::string missing = original, wrong = original;
        missing.replace(at + 1, key.size(), "other");
        size_t value = original.find_first_not_of(" ", end + 2), stop = value;
        for (int depth = 0; depth > 0 || (original[stop] != ',' && original[stop] != '}' && original[stop] != '\n'); ++stop) {
          depth += original[stop] == '{' || original[stop] == '[';
          depth -= original[stop] == '}' || original[stop] == ']';
        }
        wrong.replace(value, stop - value, original[value] == '"' ? "7" : "\"text\"");
        for (const std::string& text : {missing, wrong}) {
          data.write(path, text);
          const SimPtr sim(dt_create(&config));
          const std::string error = dt_last_error();
          const bool good = !sim && error.find(file) != std::string::npos && error.find(key) != std::string::npos;
          if (!CHECK(good)) std::printf("  %s, %s: %s\n", file, key.c_str(), error.c_str());
        }
      }
      at = next;
    }
    data.write(path, original);
  }
  CHECK(keys > 90);

  const auto error_with = [&](const char* file, const char* from, const char* to) {
    const std::string path = data.path(file), original = data.read(path);
    std::string text = original;
    text.replace(text.find(from), std::strlen(from), to);
    data.write(path, text);
    const SimPtr sim(dt_create(&config));
    CHECK(!sim);
    data.write(path, original);
    return std::string(dt_last_error());
  };
  const auto names = [](const std::string& error, const char* file, const char* key) {
    const bool found = error.find(file) != std::string::npos && error.find(key) != std::string::npos;
    if (!found) std::printf("  %s\n", error.c_str());
    return found;
  };
  const char* world = "worlds/test_area.json";
  CHECK(names(error_with(world, "\"depth_m\": 0.5", "\"depth_m\": -0.5"), world, "field.zones[0].depth_m"));
  CHECK(names(error_with(world, "\"name\"", "\"colour\": 1, \"name\""), world, "colour"));
  CHECK(names(error_with(world, "wet_mud", "custard"), world, "field.zones[0].kind"));
  CHECK(names(error_with(world, "\"length_m\": 60", "\"length_m\": 50"), world, "field.length_m"));
  CHECK(names(error_with(world, "\"run_up_m\": 150", "\"run_up_m\": 900"), world, "run_up_m"));
  CHECK(names(error_with(world, "\"width_m\": 240", "\"width_m\": 100"), world, "width_m"));
  CHECK(names(error_with("materials.json", "firm_mud", "other_mud"), "materials.json", "materials[2].name"));
  CHECK(names(error_with("vehicles/race_truck.json", "v12_petrol", "kazoo"), "race_truck.json",
              "engine_sound"));
}

TEST(mass_conserved_with_clods_over_10_min_recording) {
  const TempDir temp;
  Session session(kConfig);
  session.record(temp.path("long.rec"));
  const Simulation& sim = session.simulation();
  Driver driver;
  size_t most_clods = 0;
  double worst = 0, most_airborne = 0;
  std::vector<double> cost;
  for (uint64_t t = 0; t < 600 * 240; ++t) {
    const auto begin = std::chrono::steady_clock::now();
    session.tick(driver.next(t));
    cost.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
    most_clods = std::max(most_clods, sim.clods().list().size());
    if (t % 2400 == 2399) {
      worst = std::max(worst, std::abs(sim.soil_balance()));
      most_airborne = std::max(most_airborne, sim.clods().mass());
      CHECK(is_finite(sim.truck().body.position));
    }
  }
  session.stop_recording();
  std::sort(cost.begin(), cost.end());
  const double thrown = sim.thrown_mass();
  std::printf("  thrown %.0f kg, largest error %.4f kg (%.5f %%), at most %zu clods, %.1f kg in the air\n", thrown, worst,
              100 * worst / thrown, most_clods, most_airborne);
  std::printf("  tick: median %.3f ms, 99 %% %.3f ms, longest %.2f ms\n", cost[cost.size() / 2],
              cost[cost.size() * 99 / 100], cost.back());
  CHECK(thrown > 2000);
  CHECK(most_clods > 300 && most_clods <= 6000);
  CHECK(worst < 0.001 * thrown);
  CHECK(load_recording(temp.path("long.rec")).end == 600 * 240);
}

TEST(replay_gives_same_hash) {
  const TempDir temp;
  const std::string path = temp.path("drive.rec");
  constexpr uint64_t kStart = 300, kEnd = 30 * 240;
  Session session(kConfig);
  Driver driver;
  uint64_t at_start = 0, half_way = 0;
  for (uint64_t t = 0; t < kEnd; ++t) {
    if (t == kStart) {
      at_start = session.simulation().hash();
      session.record(path);
    }
    if (t == kEnd / 2) half_way = session.simulation().hash();
    session.tick(driver.next(t + 3 * 240));
  }
  session.stop_recording();
  const uint64_t at_end = session.simulation().hash();
  CHECK(at_start != at_end && half_way != at_end);

  std::vector<std::thread> players;
  for (const int threads : {1, 3, 8}) {
    players.emplace_back([&, threads] {
      Session player({DT_DATA_DIR, "test_area", "race_truck", 99});
      player.replay(path);
      player.simulation().soil().set_thread_count(threads);
      CHECK(player.simulation().hash() == at_start);
      while (player.replaying()) {
        if (player.simulation().ticks() == kEnd / 2) CHECK(player.simulation().hash() == half_way);
        player.tick(pedals(1, 1, 1));
      }
      CHECK(player.simulation().ticks() == kEnd);
      if (!CHECK(player.simulation().hash() == at_end)) std::printf("  with %d threads\n", threads);
    });
  }
  for (std::thread& player : players) player.join();
}

TEST(tuning_change_is_replayed) {
  const TempDir temp;
  const std::string path = temp.path("tuned.rec"), again = temp.path("again.rec");
  const auto slider = [](dt_sim* sim, const char* id) {
    dt_tunable t{};
    for (int i = 0; i < dt_tunable_count(sim); ++i) {
      if (dt_get_tunable(sim, i, &t) && std::string(t.id) == id) return t;
    }
    CHECK(false);
    return t;
  };
  uint64_t hashes[2];
  for (const bool change : {false, true}) {
    const SimPtr sim = create();
    // Before the first tick, before the recording and while it runs.
    if (change) CHECK(dt_set_tunable(sim.get(), "tire.lug_grip", 0.5f) == 1);
    const dt_input input = pedals(1, 0.2f);
    dt_set_input(sim.get(), &input);
    dt_step(sim.get(), 60);
    CHECK(dt_record(sim.get(), path.c_str()) == 1);
    dt_step(sim.get(), 60);
    if (change) CHECK(dt_set_tunable(sim.get(), "gravel.friction_deg", 1000) == 1);
    CHECK_NEAR(slider(sim.get(), "gravel.friction_deg").value, change ? 50 : 36, 1e-4);
    dt_step(sim.get(), 120);
    hashes[change] = dt_state_hash(sim.get());
    CHECK(dt_record(sim.get(), nullptr) == 1);
  }
  CHECK(hashes[0] != hashes[1]);

  const SimPtr sim = create();
  const dt_tunable before = slider(sim.get(), "gravel.friction_deg");
  CHECK(dt_replay(sim.get(), path.c_str()) == 1);
  CHECK(slider(sim.get(), "tire.lug_grip").value == 0.5f);
  CHECK(dt_record(sim.get(), again.c_str()) == 1);
  dt_step(sim.get(), 59);
  CHECK_NEAR(slider(sim.get(), "gravel.friction_deg").value, 36, 1e-4);
  dt_step(sim.get(), 2);
  CHECK_NEAR(slider(sim.get(), "gravel.friction_deg").value, 50, 1e-4);
  dt_step(sim.get(), 119);
  CHECK(dt_state_hash(sim.get()) == hashes[1]);
  CHECK(std::string(before.id) == "gravel.friction_deg" && std::string(before.group) == "gravel");

  // A replay can be recorded in turn.
  CHECK(dt_record(sim.get(), nullptr) == 1);
  CHECK(dt_replay(sim.get(), again.c_str()) == 1);
  dt_step(sim.get(), 180);
  CHECK(dt_state_hash(sim.get()) == hashes[1]);
}

TEST(damaged_and_foreign_recordings_are_refused) {
  const TempData data;
  const std::string path = data.path("a.rec"), broken = data.path("b.rec");
  const dt_config config{data.dir.c_str(), "test_area", "race_truck", 1};
  SimPtr sim(dt_create(&config));
  if (!CHECK(sim != nullptr)) return;
  const dt_input input = pedals(1);
  dt_set_input(sim.get(), &input);
  CHECK(dt_record(sim.get(), path.c_str()) == 1);
  dt_step(sim.get(), 700);
  CHECK(dt_record(sim.get(), nullptr) == 1);
  const uint64_t hash = dt_state_hash(sim.get());
  const std::string good = data.read(path);
  const auto refused = [&](const std::string& text) {
    data.write(broken, text);
    const bool ok = dt_replay(sim.get(), broken.c_str()) == 0 && std::string(dt_last_error()).find("b.rec") != std::string::npos &&
                    dt_state_hash(sim.get()) == hash;
    if (!ok) std::printf("  %s\n", dt_last_error());
    return ok;
  };
  CHECK(refused(""));
  CHECK(refused("hello, this is not a recording at all"));
  for (const size_t length : {9u, 14u, 40u, 200u}) CHECK(refused(good.substr(0, length)));
  std::string noise = good;
  noise[noise.size() - 9] = 'x';
  CHECK(refused(noise));

  // Without its end, as after a crash, it still plays up to the last full second.
  data.write(broken, good.substr(0, good.size() - 12));
  CHECK(dt_replay(sim.get(), broken.c_str()) == 1);
  dt_step(sim.get(), 480);

  const std::string world = data.path("worlds/test_area.json");
  std::string text = data.read(world);
  text.replace(text.find("\"depth_m\": 0.5"), 14, "\"depth_m\": 0.4");
  data.write(world, text);
  CHECK(dt_replay(sim.get(), path.c_str()) == 0);
  CHECK(std::string(dt_last_error()).find("other data files") != std::string::npos);
}

TEST(destroying_a_sim_finishes_its_recording) {
  const TempDir temp;
  const std::string path = temp.path("open.rec");
  uint64_t hash;
  {
    const SimPtr sim = create();
    CHECK(dt_record(sim.get(), path.c_str()) == 1);
    const dt_input input = pedals(1);
    dt_set_input(sim.get(), &input);
    dt_step(sim.get(), 100);
    hash = dt_state_hash(sim.get());
  }
  CHECK(load_recording(path).end == 100);
  const SimPtr sim = create();
  CHECK(dt_replay(sim.get(), path.c_str()) == 1);
  dt_step(sim.get(), 100);
  CHECK(dt_state_hash(sim.get()) == hash);
}

TEST(stall_never_catches_up_more_than_0_1_s) {
  constexpr double kTick = 1.0 / 240;
  Pacer pacer(100, kTick);
  const auto run = [&](double now) {
    int ticks = 0;
    for (; pacer.due(now); ++ticks) pacer.take();
    return ticks;
  };
  CHECK(run(100) == 0);
  CHECK_IN_RANGE(run(100 + 1.0 / 60), 3, 4);
  CHECK_IN_RANGE(run(100 + 1.0 / 60 + 0.05), 11, 13);
  for (const double stall : {0.2, 3.0, 3600.0}) {
    const double now = pacer.next() + stall;
    CHECK_IN_RANGE(run(now), 23, 24);
    CHECK(run(now) == 0);
    CHECK_IN_RANGE(run(now + 0.01), 2, 3);
  }
  // Ticks that take longer than they last must not pile up either.
  double now = pacer.next();
  int ticks = 0;
  for (int i = 0; i < 1000 && pacer.due(now); ++i, ++ticks) {
    pacer.take();
    now += 2 * kTick;
  }
  CHECK(ticks == 1000);
  CHECK_IN_RANGE(run(now), 23, 24);
}

TEST(input_is_released_when_the_host_falls_silent) {
  const SimPtr sim = create();
  dt_step(sim.get(), 120);
  const dt_input input = pedals(1);
  CHECK(dt_start(sim.get()) == 1);
  dt_set_input(sim.get(), &input);
  sleep_ms(400);
  CHECK(frame_of(sim.get()).engine_load > 0.5f);
  sleep_ms(500);
  CHECK(frame_of(sim.get()).engine_load < 0.2f);
  dt_set_input(sim.get(), &input);
  sleep_ms(200);
  CHECK(frame_of(sim.get()).engine_load > 0.5f);
}

TEST(leaving_area_is_safe) {
  Session session(kConfig);
  const Simulation& sim = session.simulation();
  dt_input input = pedals(1);
  double lowest = 1e9, highest = -1e9;
  int seconds_outside = 0;
  for (int t = 0; t < 40 * 240 && seconds_outside < 12; ++t) {
    const Body& body = sim.truck().body;
    const Vec3 ahead = body.rotation * Vec3{0, 0, -1};
    // To the right, across the flat straight and the edge at +x.
    const double heading = std::atan2(ahead.x, -ahead.z);
    input.steer = static_cast<float>(std::clamp(1.2 * (M_PI / 2 - heading), -0.5, 0.5));
    input.throttle = heading < 1 ? 0.4f : 1.0f;
    session.tick(input);
    if (sim.world()->inside(static_cast<float>(body.position.x), static_cast<float>(body.position.z))) continue;
    lowest = std::min(lowest, body.position.y);
    highest = std::max(highest, body.position.y);
    seconds_outside += t % 240 == 0;
  }
  const Body& body = sim.truck().body;
  std::printf("  %.0f m from the centre at %.0f km/h, height of the body %.2f to %.2f m\n", length(body.position),
              3.6 * length(body.velocity), lowest, highest);
  CHECK(seconds_outside == 12);
  CHECK(body.position.x > 400);
  CHECK(length(body.velocity) > 25);
  CHECK((body.rotation * Vec3{0, 1, 0}).y > 0.99);
  CHECK(lowest > 0.5 && highest < 0.95);
  CHECK(sim.soil().height(static_cast<float>(body.position.x) + 50, 300) == 0);
  CHECK(std::abs(sim.soil_balance()) < 0.1);
}

TEST(reset_puts_the_truck_on_its_wheels_and_twice_at_the_start) {
  Session session(kConfig);
  const Simulation& sim = session.simulation();
  const auto run = [&](const dt_input& input, int ticks) {
    for (int i = 0; i < ticks; ++i) session.tick(input);
  };
  dt_input press{};
  press.reset = 1;
  run(pedals(1), 9 * 240);
  run(pedals(1, 1), 240);
  const Vec3 before = sim.truck().body.position;
  run(press, 1);
  CHECK(std::hypot(sim.truck().body.position.x - before.x, sim.truck().body.position.z - before.z) < 0.1);
  CHECK(length(sim.truck().body.velocity) < 0.1);
  run(press, 50);
  run({}, 400);
  CHECK(std::hypot(sim.truck().body.position.x - before.x, sim.truck().body.position.z - before.z) < 1);
  CHECK((sim.truck().body.rotation * Vec3{0, 1, 0}).y > 0.95);
  CHECK(std::abs(sim.soil_balance()) < 0.001 * sim.thrown_mass());
  run({}, 400);
  run(press, 5);
  run({}, 5);
  run(press, 5);
  run({}, 5);
  CHECK(length(sim.truck().body.position - sim.world()->start()) < 1);
  Snapshot shot;
  sim.fill(shot);
  CHECK(!shot.cut);
}

TEST(reverse_brakes_a_truck_that_rolls_forward) {
  Session session(kConfig);
  dt_input input = pedals(1);
  for (int i = 0; i < 4 * 240; ++i) session.tick(input);
  const float fast = session.simulation().truck().forward_speed;
  input.reverse = 1;
  for (int i = 0; i < 240; ++i) session.tick(input);
  CHECK(session.simulation().truck().forward_speed < fast - 4);
  for (int i = 0; i < 5 * 240; ++i) session.tick(input);
  CHECK(session.simulation().truck().forward_speed < -1);
}

TEST(clods_keep_to_their_limit_and_lose_nothing) {
  const Materials materials = load_materials(DT_DATA_DIR "/materials.json");
  const World world = load_world(DT_DATA_DIR "/worlds/test_area.json", materials, 1);
  for (const float limit : {6000.0f, 50.0f, 0.0f}) {
    Tuning tuning;
    SoilField soil(materials, world, tuning);
    Clods clods(materials, tuning, 1);
    tuning.set("clods.limit", limit);
    double given = 0;
    size_t most = 0;
    int buried = 0;
    for (int t = 0; t < 6 * 240; ++t) {
      for (int source = 0; t < 2 * 240 && source < Clods::kSources; ++source) {
        // About what four bogged wheels throw, and a trickle too small for a clod of its own.
        const double kg = source % 3 == 0 ? 0.4 : 1e-5;
        clods.emit(source, kg, {source - 6.0, 0.1, 90 - 0.1 * t}, {3, 9, 2}, DT_MATERIAL_WET_MUD, 0.35f, soil);
        given += kg;
      }
      clods.step(soil, 1.0f / 240);
      most = std::max(most, clods.list().size());
      for (const Clod& c : clods.list()) {
        buried += c.y < soil.height(c.x, c.z) - 0.5f;
      }
      if (t % 4 == 3) soil.relax(1.0 / 60, {});
      if (t == 240) CHECK_NEAR(soil.total_mass() - soil.original_mass() + clods.mass(), given, 1e-4 * given);
    }
    std::printf("  limit %.0f: at most %zu clods\n", limit, most);
    CHECK(buried == 0);
    CHECK(most <= static_cast<size_t>(limit));
    CHECK(limit == 0 || most >= 50);
    CHECK(clods.list().empty() && clods.mass() == 0);
    CHECK_NEAR(soil.total_mass() - soil.original_mass(), given, 1e-4 * given);
  }
}

TEST(wheels_that_spin_in_their_holes_go_on_throwing_mud) {
  const SimPtr sim = create();
  // At 50 km/h into the mud, a stop and full throttle.
  const auto drive = [&](const dt_input& input, auto&& done) {
    for (int i = 0; i < 240 * 30 && !done(frame_of(sim.get())); i += 4) {
      dt_input now = input;
      if (std::abs(frame_of(sim.get()).velocity.z) > 13.9f) now.throttle = 0;
      dt_set_input(sim.get(), &now);
      dt_step(sim.get(), 4);
    }
  };
  drive(pedals(0.7f), [](const dt_frame& f) { return f.body.pos.z < 75; });
  drive(pedals(0, 0, 1), [](const dt_frame& f) { return std::abs(f.velocity.z) < 0.3f; });
  const double stopped = frame_of(sim.get()).time;
  drive(pedals(1), [&](const dt_frame& f) { return f.time > stopped + 9; });
  const dt_frame f = frame_of(sim.get());
  dt_spray spray[12];
  const int count = dt_get_spray(sim.get(), spray, 12);
  for (int w = 0; w < 4; ++w) {
    float flow = 0;
    for (int i = 0; i < count; ++i) {
      const double dx = spray[i].pos.x - f.wheel[w].pose.pos.x, dz = spray[i].pos.z - f.wheel[w].pose.pos.z;
      if (spray[i].kind == DT_SPRAY_MUD && std::hypot(dx, dz) < 1) flow += spray[i].amount;
    }
    std::printf("  wheel %d slips by %.1f m/s, %.2f m deep: %.1f kg/s\n", w, f.wheel[w].slip_speed, f.wheel[w].sinkage, flow);
    CHECK(f.wheel[w].slip_speed > 5 && f.wheel[w].sinkage > 0.15f);
    CHECK(flow > 8);
  }
}

TEST(frame_interpolates_between_ticks) {
  dt_frame a{}, b{};
  a.time = 1;
  b.time = 1 + 1.0 / 240;
  a.body.rot = a.camera.rot = b.camera.rot = {0, 0, 0, 1};
  b.body.rot = {0, std::sin(0.1f), 0, std::cos(0.1f)};
  b.body.pos = {1, 2, 3};
  for (int i = 0; i < 4; ++i) a.wheel[i].pose.rot = b.wheel[i].pose.rot = {0, 0, 0, 1};
  a.wheel[1].spin_angle = 3.1f;
  b.wheel[1].spin_angle = -3.1f;
  b.gear = 3;
  const dt_frame middle = interpolate(a, b, 0.5);
  CHECK_NEAR(middle.time, 1 + 0.5 / 240, 1e-9);
  CHECK_NEAR(middle.body.pos.z, 1.5, 1e-6);
  CHECK_NEAR(middle.body.rot.y, std::sin(0.05), 1e-6);
  CHECK_NEAR(std::abs(middle.wheel[1].spin_angle), M_PI, 1e-5);
  CHECK(middle.gear == 3);

  const SimPtr sim = create();
  const dt_input input = pedals(1);
  dt_set_input(sim.get(), &input);
  dt_step(sim.get(), 3 * 240);
  const dt_frame still = frame_of(sim.get());
  CHECK(still.time == still.tick / 240.0);
  CHECK(dt_start(sim.get()) == 1);
  std::vector<dt_frame> frames;
  int between = 0;
  for (int i = 0; i < 300; ++i) {
    dt_set_input(sim.get(), &input);
    frames.push_back(frame_of(sim.get()));
    std::this_thread::sleep_for(std::chrono::microseconds(1300));
  }
  dt_stop(sim.get());
  double worst = 0;
  for (size_t i = 1; i < frames.size(); ++i) {
    const dt_frame &p = frames[i - 1], &q = frames[i];
    const double ticks = q.time * 240;
    between += std::abs(ticks - std::round(ticks)) > 0.05;
    // Never further back than one tick, and at most half a tick ahead.
    CHECK(q.time * 240 > static_cast<double>(q.tick) - 1.001 && q.time * 240 < static_cast<double>(q.tick) + 0.501);
    CHECK(q.time >= p.time);
    const double expected = p.body.pos.z + (p.velocity.z + q.velocity.z) / 2 * (q.time - p.time);
    worst = std::max(worst, std::abs(q.body.pos.z - expected));
  }
  std::printf("  %d of %zu frames between ticks, off the path by at most %.2f mm\n", between, frames.size(), 1000 * worst);
  CHECK(between > 200);
  CHECK(worst < 0.003);
}

TEST(tiles_delivered_nearest_first_with_versions) {
  const SimPtr sim = create();
  const dt_vec3 viewer = frame_of(sim.get()).camera.pos;
  std::vector<dt_tile> out(40);
  std::map<std::tuple<int, int, int>, uint32_t> versions;
  double last = 0;
  int total = 0;
  while (const int count = dt_take_tiles(sim.get(), viewer, out.data(), 40)) {
    for (int i = 0; i < count; ++i) {
      const dt_tile& t = out[static_cast<size_t>(i)];
      const double distance = tile_distance(t, viewer);
      CHECK(distance >= last - 1e-6);
      last = distance;
      CHECK(versions.emplace(std::tuple{t.lod, t.tx, t.tz}, t.version).second);
    }
    total += count;
    if (!CHECK(total < 3000)) return;
  }
  std::printf("  %d tiles around a new viewer\n", total);
  CHECK(last > 115);

  // Every place within 120 m is covered with the detail of its ring.
  for (int i = 0; i < 2000; ++i) {
    const double angle = i * 2.399963, r = 119.9 * std::sqrt(i / 2000.0);
    const double x = viewer.x + r * std::cos(angle), z = viewer.z + r * std::sin(angle);
    const int lod = r < 15 ? 0 : (r < 30 ? 1 : (r < 60 ? 2 : 3));
    const double size = 1.6 * (1 << lod);
    CHECK(versions.count({lod, static_cast<int>(std::floor(x / size)), static_cast<int>(std::floor(z / size))}) == 1);
  }

  dt_step(sim.get(), 4);
  const dt_input input = pedals(1);
  dt_set_input(sim.get(), &input);
  dt_step(sim.get(), 236);
  int changed = 0;
  last = 0;
  while (const int count = dt_take_tiles(sim.get(), viewer, out.data(), 40)) {
    for (int i = 0; i < count; ++i) {
      const dt_tile& t = out[static_cast<size_t>(i)];
      CHECK(t.version > versions[{t.lod, t.tx, t.tz}]);
      versions[{t.lod, t.tx, t.tz}] = t.version;
      CHECK(tile_distance(t, viewer) >= last - 1e-6);
      last = tile_distance(t, viewer);
    }
    changed += count;
  }
  std::printf("  %d changed after a second of driving\n", changed);
  CHECK_IN_RANGE(changed, 8, total / 4);
}

TEST(tiles_match_the_ground_and_each_other) {
  const SimPtr sim = create();
  const dt_input input = pedals(1);
  dt_set_input(sim.get(), &input);
  TileMap tiles;
  for (int i = 0; i < 9; ++i) {
    dt_step(sim.get(), 240);
    take_all(sim.get(), frame_of(sim.get()).camera.pos, tiles);
  }
  // In the wet mud, with fresh ruts.
  const dt_frame frame = frame_of(sim.get());
  int rutted = 0, touching = 0;
  for (const auto& [key, tile] : tiles) {
    if (tile_distance(tile.info, frame.camera.pos) > 15) continue;
    const double spacing = 0.05 * (1 << tile.info.lod);
    if (tile.info.lod == 0) {
      for (int k = 0; k < 33 * 33; k += 7) {
        const float x = static_cast<float>((tile.info.tx * 32 + k % 33) * spacing);
        const float z = static_cast<float>((tile.info.tz * 32 + k / 33) * spacing);
        CHECK_NEAR(tile.height[static_cast<size_t>(k)], dt_ground_height(sim.get(), x, z), 0.002);
        rutted += tile.surface[static_cast<size_t>(4 * k + 3)] > 50;
      }
    }
    const auto right = tiles.find({tile.info.lod, tile.info.tx + 1, tile.info.tz});
    const auto below = tiles.find({tile.info.lod, tile.info.tx, tile.info.tz + 1});
    for (int k = 0; k < 33; ++k) {
      if (right != tiles.end() && tile_distance(right->second.info, frame.camera.pos) < 15 && tile.info.lod == 0) {
        CHECK(tile.height[static_cast<size_t>(k * 33 + 32)] == right->second.height[static_cast<size_t>(k * 33)]);
        ++touching;
      }
      if (below != tiles.end() && tile_distance(below->second.info, frame.camera.pos) < 15 && tile.info.lod == 0) {
        CHECK(tile.height[static_cast<size_t>(32 * 33 + k)] == below->second.height[static_cast<size_t>(k)]);
      }
    }
  }
  CHECK(rutted > 20);
  CHECK(touching > 1000);
}

TEST(own_ruts_available_at_60_m) {
  const SimPtr sim = create();
  dt_input input = pedals(1);
  dt_set_input(sim.get(), &input);
  while (frame_of(sim.get()).body.pos.z > 60) dt_step(sim.get(), 24);
  CHECK(frame_of(sim.get()).tick < 20 * 240);
  dt_step(sim.get(), 480);
  // The ruts begin about at z = 98. The viewer stands on the run-up, once near them and once 60 m away from z = 90.
  for (const bool returning : {false, true}) {
    const SimPtr other = returning ? create() : nullptr;
    TileMap tiles;
    const dt_vec3 viewer{0, 1.5f, 150};
    if (returning) take_all(sim.get(), {0, 1.5f, 600}, tiles);
    take_all(sim.get(), viewer, tiles);
    int seen_rows = 0;
    double deepest = 0;
    for (float z = 92; z > 88; z -= 0.4f) {
      int most = 0;
      for (const auto& [key, tile] : tiles) {
        if (tile.info.lod < 2) continue;
        const double spacing = 0.05 * (1 << tile.info.lod);
        for (int k = 0; k < 33 * 33; ++k) {
          const double x = (tile.info.tx * 32 + k % 33) * spacing, tz = (tile.info.tz * 32 + k / 33) * spacing;
          if (std::abs(tz - z) > spacing || std::abs(x) > 3) continue;
          most = std::max<int>(most, tile.surface[static_cast<size_t>(4 * k + 3)]);
          deepest = std::min<double>(deepest, tile.height[static_cast<size_t>(k)]);
        }
      }
      seen_rows += most > 50;
    }
    std::printf("  %d of 10 rows show the rut, down to %.1f cm\n", seen_rows, 100 * deepest);
    CHECK(seen_rows >= 9);
    CHECK(deepest < -0.03);
  }
}

namespace {

// The coarsest tiles as a host keeps them for the distance.
struct FarMap {
  SimPtr sim = create();
  TileMap tiles;

  FarMap() {
    for (const float z : {-50.0f, 70.0f, 190.0f}) see({0, 1.5f, z});
  }
  int see(dt_vec3 viewer) {
    TileMap news;
    take_all(sim.get(), viewer, news);
    int count = 0;
    for (auto& [key, tile] : news) {
      if (std::get<0>(key) != 3) continue;
      tiles[key] = std::move(tile);
      ++count;
    }
    return count;
  }
  void drive_to(float z) {
    const dt_input input = pedals(1);
    dt_set_input(sim.get(), &input);
    while (frame_of(sim.get()).body.pos.z > z) {
      dt_step(sim.get(), 4);
      see(frame_of(sim.get()).camera.pos);
    }
  }
};

int rutted_samples(const TileMap& tiles) {
  int count = 0;
  for (const auto& [key, tile] : tiles) {
    for (size_t k = 3; k < tile.surface.size(); k += 4) count += tile.surface[k] > 50;
  }
  return count;
}

}  // namespace

TEST(ruts_reach_the_far_map_when_the_viewer_is_put_away) {
  // Still remembered, forgotten at once, and beyond the reach of every ring.
  for (const float away : {200.0f, 290.0f, 5000.0f}) {
    FarMap far;
    far.drive_to(60);
    far.see({0, 1.5f, away});
    CHECK(far.see({0, 1.5f, away}) == 0);
    const int kept = rutted_samples(far.tiles);
    const TileMap before = far.tiles;

    far.see({0, 1.5f, 6000});
    far.see({0, 1.5f, 160});
    int different = 0;
    double off = 0;
    for (const auto& [key, tile] : before) {
      const Tile& now = far.tiles[key];
      different += tile.surface != now.surface;
      for (size_t k = 0; k < tile.height.size(); ++k) off = std::max<double>(off, std::abs(tile.height[k] - now.height[k]));
    }
    std::printf("  put to z = %.0f: %d rutted samples of %d, %d tiles differ, heights by %.2f mm\n", away, kept,
                rutted_samples(far.tiles), different, 1000 * off);
    CHECK(kept > 50);
    CHECK(different == 0);
    CHECK(off < 1e-4);
  }
}

TEST(far_tiles_do_not_lose_ruts_that_are_no_longer_loaded) {
  FarMap far;
  far.drive_to(45);
  far.see({0, 1.5f, 130});
  // The tile that ends at z = 64 stays known although its far half is given up and does not come back.
  far.see({0, 1.5f, 235});
  const int before = rutted_samples(far.tiles);
  far.see({0, 1.5f, 200});
  const int after = rutted_samples(far.tiles);
  std::printf("  %d rutted samples before, %d after\n", before, after);
  CHECK(before > 200);
  CHECK(after == before);
}
