#include "dt/dt_api.h"

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <string>

#include "sim/runtime.h"

struct dt_sim {
  dt::Runtime runtime;
};

namespace {

thread_local std::string last_error;

void need(const void* pointer, const char* what) {
  if (!pointer) throw std::invalid_argument(std::string(what) + " is NULL");
}

// No exception may reach a host. It gets `on_failure` and the message in dt_last_error.
template <class T, class F>
T guarded(T on_failure, F&& f) noexcept {
  try {
    try {
      return f();
    } catch (const std::exception& e) {
      last_error = e.what();
    } catch (...) {
      last_error = "unknown error";
    }
  } catch (...) {
    // Not even the message fits into memory.
  }
  return on_failure;
}

template <class F>
int succeeds(dt_sim* sim, F&& f) noexcept {
  return guarded(0, [&] {
    need(sim, "dt_sim");
    f(sim->runtime);
    return 1;
  });
}

template <class T, class F>
int fills(dt_sim* sim, T* out, int max, F&& f) noexcept {
  return guarded(0, [&] {
    need(sim, "dt_sim");
    if (max <= 0) return 0;
    need(out, "the output array");
    return f(sim->runtime);
  });
}

}  // namespace

extern "C" {

int dt_api_version(void) { return DT_API_VERSION; }

const char* dt_last_error(void) { return last_error.c_str(); }

dt_sim* dt_create(const dt_config* config) {
  return guarded(static_cast<dt_sim*>(nullptr), [&] {
    last_error.clear();
    if (!config || !config->data_dir || !config->world || !config->vehicle) {
      throw std::invalid_argument("dt_config needs data_dir, world and vehicle");
    }
    return new dt_sim{dt::Runtime(dt::SimConfig{config->data_dir, config->world, config->vehicle, config->seed})};
  });
}

void dt_destroy(dt_sim* sim) {
  guarded(0, [&] {
    delete sim;
    return 1;
  });
}

int dt_start(dt_sim* sim) {
  return succeeds(sim, [](dt::Runtime& r) { r.start(); });
}

void dt_stop(dt_sim* sim) {
  if (sim) succeeds(sim, [](dt::Runtime& r) { r.stop(); });
}

void dt_step(dt_sim* sim, int ticks) {
  succeeds(sim, [&](dt::Runtime& r) { r.step(ticks); });
}

void dt_set_input(dt_sim* sim, const dt_input* input) {
  succeeds(sim, [&](dt::Runtime& r) {
    need(input, "dt_input");
    r.set_input(*input);
  });
}

int dt_get_frame(dt_sim* sim, dt_frame* frame) {
  return succeeds(sim, [&](dt::Runtime& r) {
    need(frame, "dt_frame");
    r.frame(frame);
  });
}

int dt_take_tiles(dt_sim* sim, dt_vec3 viewer, dt_tile* out, int max) {
  return fills(sim, out, max, [&](dt::Runtime& r) { return r.tiles(viewer, out, max); });
}

int dt_get_clods(dt_sim* sim, dt_clod* out, int max) {
  return fills(sim, out, max, [&](dt::Runtime& r) { return r.clods(out, max); });
}

int dt_get_spray(dt_sim* sim, dt_spray* out, int max) {
  return fills(sim, out, max, [&](dt::Runtime& r) { return r.spray(out, max); });
}

int dt_get_rocks(dt_sim* sim, dt_rock* out, int max) {
  return fills(sim, out, max, [&](dt::Runtime& r) { return r.rocks(out, max); });
}

float dt_ground_height(dt_sim* sim, float x, float z) {
  return guarded(0.0f, [&] {
    need(sim, "dt_sim");
    return sim->runtime.ground_height(x, z);
  });
}

void dt_render_audio(dt_sim* sim, float* interleaved_stereo, int frames, int sample_rate) {
  if (!interleaved_stereo || frames <= 0) return;
  if (!sim || sample_rate <= 0) {
    std::fill_n(interleaved_stereo, 2 * static_cast<size_t>(frames), 0.0f);
    return;
  }
  sim->runtime.render_audio(interleaved_stereo, frames, sample_rate);
}

int dt_tunable_count(dt_sim* sim) {
  return guarded(0, [&] {
    need(sim, "dt_sim");
    return sim->runtime.tunable_count();
  });
}

int dt_get_tunable(dt_sim* sim, int index, dt_tunable* out) {
  return succeeds(sim, [&](dt::Runtime& r) {
    need(out, "dt_tunable");
    *out = r.tunable(index);
  });
}

int dt_set_tunable(dt_sim* sim, const char* id, float value) {
  return succeeds(sim, [&](dt::Runtime& r) {
    need(id, "the id of the tunable");
    r.set_tunable(id, value);
  });
}

int dt_record(dt_sim* sim, const char* path) {
  return succeeds(sim, [&](dt::Runtime& r) { r.record(path); });
}

int dt_replay(dt_sim* sim, const char* path) {
  return succeeds(sim, [&](dt::Runtime& r) {
    need(path, "the path of the recording");
    r.replay(path);
  });
}

uint64_t dt_state_hash(dt_sim* sim) {
  return guarded(uint64_t{0}, [&] {
    need(sim, "dt_sim");
    return sim->runtime.hash();
  });
}

}  // extern "C"
