/* Makes the recording for the tests of the Godot shell and replays recordings without an engine.
 *
 *   drive record <data folder> <file>             drives into the wet mud, digs itself in and is put back to the start;
 *                                                 prints the seconds at which it is dug in and at the end
 *   drive hash <data folder> <file> <seconds>     prints the state hash after that part of the recording
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dt/dt_api.h"

static int fail(const char* what) {
  fprintf(stderr, "%s: %s\n", what, dt_last_error());
  return 1;
}

/* Keeps to the line x = lane. The truck looks along -z at the start. */
static void drive(dt_sim* sim, float until_z, float kmh, float lane, float most_seconds) {
  for (int i = 0; i < most_seconds * 60; ++i) {
    dt_frame f;
    dt_get_frame(sim, &f);
    if (f.body.pos.z < until_z) return;
    const dt_quat q = f.body.rot;
    const float heading = -2 * (q.x * q.z + q.w * q.y); /* x of the forward direction */
    dt_input in = {0};
    in.steer = 1.5f * ((lane - f.body.pos.x) * 0.06f - heading);
    in.steer = in.steer > 1 ? 1 : (in.steer < -1 ? -1 : in.steer);
    in.throttle = f.speed_kmh < kmh ? 1.0f : 0.1f;
    dt_set_input(sim, &in);
    dt_step(sim, 4);
  }
}

static void hold(dt_sim* sim, dt_input in, int ticks) {
  dt_set_input(sim, &in);
  dt_step(sim, ticks);
}

int main(int argc, char** argv) {
  const int recording = argc == 4 && !strcmp(argv[1], "record");
  if (!recording && !(argc == 5 && !strcmp(argv[1], "hash"))) return fail("usage: drive record|hash <data> <file> [seconds]");
  const dt_config config = {argv[2], "test_area", "race_truck", 1};
  dt_sim* sim = dt_create(&config);
  if (!sim) return fail("dt_create");
  if (recording) {
    if (!dt_record(sim, argv[3])) return fail("dt_record");
    dt_frame f;
    drive(sim, 75, 50, 0, 40);
    do {
      hold(sim, (dt_input){.brake = 1}, 60);
      dt_get_frame(sim, &f);
    } while (f.speed_kmh > 1 && f.time < 40);
    hold(sim, (dt_input){.throttle = 1}, 1200); /* digs itself in */
    dt_get_frame(sim, &f);
    const double dug_in = f.time;
    for (int press = 0; press < 2; ++press) {
      hold(sim, (dt_input){.reset = 1}, 24);
      hold(sim, (dt_input){0}, 24);
    }
    hold(sim, (dt_input){0}, 240);
    dt_get_frame(sim, &f);
    if (!dt_record(sim, NULL)) return fail("dt_record");
    printf("%.4f %.4f\n", dug_in, f.time);
  } else {
    if (!dt_replay(sim, argv[3])) return fail("dt_replay");
    dt_step(sim, (int)(atof(argv[4]) * 240 + 0.5));
    printf("%016llx\n", (unsigned long long)dt_state_hash(sim));
  }
  dt_destroy(sim);
  return 0;
}
