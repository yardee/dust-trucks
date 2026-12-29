/* Pure C host: calls every dt_* function once and prints the state hash of one second of driving. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "dt/dt_api.h"

static int failures = 0;

static void expect(int ok, const char* what) {
  if (!ok) {
    ++failures;
    printf("failed: %s (%s)\n", what, dt_last_error());
  }
}

int main(int argc, char** argv) {
  const dt_config config = {argc > 1 ? argv[1] : "data", "test_area", "race_truck", 1};
  expect(dt_api_version() == DT_API_VERSION, "header and library versions match");

  dt_sim* sim = dt_create(&config);
  if (!sim) {
    printf("dt_create failed: %s\n", dt_last_error());
    return 1;
  }

  const dt_input input = {.throttle = 0.5f, .steer = 0.1f};
  dt_set_input(sim, &input);
  dt_step(sim, 240);
  const uint64_t hash = dt_state_hash(sim);

  dt_frame frame;
  expect(dt_get_frame(sim, &frame) == 1, "frame is available");
  expect(frame.tick == 240, "240 ticks were simulated");

  dt_tile tiles[16];
  dt_clod clods[16];
  dt_spray spray[16];
  dt_rock rocks[16];
  int count = dt_take_tiles(sim, frame.body.pos, tiles, 16);
  expect(count >= 0 && count <= 16, "tile count is within the limit");
  count = dt_get_clods(sim, clods, 16);
  expect(count >= 0 && count <= 16, "clod count is within the limit");
  count = dt_get_spray(sim, spray, 16);
  expect(count >= 0 && count <= 16, "spray count is within the limit");
  count = dt_get_rocks(sim, rocks, 16);
  expect(count >= 0 && count <= 16, "rock count is within the limit");

  const float height = dt_ground_height(sim, frame.body.pos.x, frame.body.pos.z);
  expect(height == height, "ground height is a number");

  float audio[2 * 480];
  dt_render_audio(sim, audio, 480, 48000);
  int audible = 1;
  for (int i = 0; i < 2 * 480; ++i) audible &= audio[i] >= -1.0f && audio[i] <= 1.0f;
  expect(audible, "audio samples are within -1..1");

  dt_tunable tunable;
  expect(dt_get_tunable(sim, dt_tunable_count(sim), &tunable) == 0, "index past the end is refused");
  expect(dt_set_tunable(sim, "no.such.tunable", 1.0f) == 0, "unknown tunable is refused");

  char path[1024];
  const char* temp = getenv("TMPDIR");
  snprintf(path, sizeof path, "%s/dt_conformance_%d.rec", temp ? temp : "/tmp", (int)getpid());
  const int recorded = dt_record(sim, path);
  dt_step(sim, 1);
  dt_record(sim, NULL);
  const int replayed = dt_replay(sim, path);
  expect(recorded == replayed, "a recording that was written can be replayed");
  remove(path);

  dt_start(sim);
  dt_stop(sim);
  dt_destroy(sim);

  if (failures == 0) printf("api %d, state hash %016llx\n", DT_API_VERSION, (unsigned long long)hash);
  return failures != 0;
}
