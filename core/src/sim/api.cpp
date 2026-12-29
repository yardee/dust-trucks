#include "dt/dt_api.h"

#include <algorithm>
#include <bit>
#include <exception>
#include <stdexcept>
#include <string>

#include "base/json.h"
#include "base/tuning.h"

struct dt_sim {
  uint32_t seed = 0;
  uint64_t tick = 0;
  dt_input input{};
  dt::Tuning tuning;
};

namespace {

constexpr double kTickSeconds = 1.0 / 240;
constexpr dt_quat kNoRotation{0, 0, 0, 1};

thread_local std::string last_error;

int not_implemented(const char* function) {
  last_error = std::string(function) + " is not implemented yet";
  return 0;
}

}  // namespace

extern "C" {

int dt_api_version(void) { return DT_API_VERSION; }

const char* dt_last_error(void) { return last_error.c_str(); }

dt_sim* dt_create(const dt_config* config) {
  last_error.clear();
  try {
    if (!config || !config->data_dir || !config->world || !config->vehicle) {
      throw std::invalid_argument("dt_config needs data_dir, world and vehicle");
    }
    const std::string data = config->data_dir;
    dt::load_json_file(data + "/materials.json")["materials"][0]["name"].string();
    dt::load_json_file(data + "/worlds/" + config->world + ".json")["field"]["zones"].size();
    dt::load_json_file(data + "/vehicles/" + config->vehicle + ".json")["mass_kg"].number();
    dt_sim* sim = new dt_sim;
    sim->seed = config->seed;
    return sim;
  } catch (const std::exception& e) {
    last_error = e.what();
  } catch (...) {
    last_error = "unknown error";
  }
  return nullptr;
}

void dt_destroy(dt_sim* sim) { delete sim; }

int dt_start(dt_sim*) { return not_implemented("dt_start"); }
void dt_stop(dt_sim*) {}

void dt_step(dt_sim* sim, int ticks) { sim->tick += static_cast<uint64_t>(std::max(ticks, 0)); }

void dt_set_input(dt_sim* sim, const dt_input* input) { sim->input = *input; }

int dt_get_frame(dt_sim* sim, dt_frame* frame) {
  *frame = {};
  frame->tick = sim->tick;
  frame->time = static_cast<double>(sim->tick) * kTickSeconds;
  frame->body.rot = frame->camera.rot = kNoRotation;
  for (dt_wheel& wheel : frame->wheel) wheel.pose.rot = kNoRotation;
  return 1;
}

int dt_take_tiles(dt_sim*, dt_vec3, dt_tile*, int) { return 0; }
int dt_get_clods(dt_sim*, dt_clod*, int) { return 0; }
int dt_get_spray(dt_sim*, dt_spray*, int) { return 0; }
int dt_get_rocks(dt_sim*, dt_rock*, int) { return 0; }
float dt_ground_height(dt_sim*, float, float) { return 0; }

void dt_render_audio(dt_sim*, float* interleaved_stereo, int frames, int) {
  std::fill_n(interleaved_stereo, 2 * std::max(frames, 0), 0.0f);
}

int dt_tunable_count(dt_sim* sim) { return sim->tuning.count(); }

int dt_get_tunable(dt_sim* sim, int index, dt_tunable* out) {
  if (index < 0 || index >= sim->tuning.count()) {
    last_error = "there is no tunable " + std::to_string(index);
    return 0;
  }
  const dt::Tunable& t = sim->tuning.at(index);
  *out = {t.id.c_str(), t.group.c_str(), t.value, t.min, t.max};
  return 1;
}

int dt_set_tunable(dt_sim* sim, const char* id, float value) {
  if (sim->tuning.set(id, value)) return 1;
  last_error = std::string("cannot set tunable ") + id;
  return 0;
}

int dt_record(dt_sim*, const char*) { return not_implemented("dt_record"); }
int dt_replay(dt_sim*, const char*) { return not_implemented("dt_replay"); }

uint64_t dt_state_hash(dt_sim* sim) {
  uint64_t hash = 0xcbf29ce484222325ULL;
  for (const uint64_t value : {sim->tick, uint64_t{sim->seed}, uint64_t{std::bit_cast<uint32_t>(sim->input.throttle)},
                               uint64_t{std::bit_cast<uint32_t>(sim->input.steer)}}) {
    hash = (hash ^ value) * 0x100000001b3ULL;
  }
  return hash;
}

}  // extern "C"
