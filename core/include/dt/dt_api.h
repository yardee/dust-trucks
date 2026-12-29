/* Metres, seconds, kilograms, newtons, radians. Right-handed, Y up, -Z forward. */
#ifndef DT_API_H
#define DT_API_H

#include <stdint.h>

#define DT_API_VERSION 1

#ifdef __cplusplus
extern "C" {
#endif

typedef struct dt_sim dt_sim;
typedef struct { float x, y, z; } dt_vec3;
typedef struct { float x, y, z, w; } dt_quat;
typedef struct { dt_vec3 pos; dt_quat rot; } dt_pose;

typedef struct { const char* data_dir; const char* world; const char* vehicle; uint32_t seed; } dt_config;

typedef struct {
  float throttle, brake, steer;      /* 0..1, 0..1, -1..1 (+ = right) */
  float handbrake, look_x, look_y;
  uint8_t digital;                   /* 1 = keyboard, core shapes the values */
  uint8_t low_range, diff_lock, reverse, next_camera, reset;  /* held state; core detects edges */
} dt_input;

typedef struct {
  dt_pose pose; float spin_angle, steer_angle, compression;
  float slip_speed, sinkage, load, tread_fill, water_depth; uint8_t material, contact;
} dt_wheel;

typedef struct {
  uint64_t tick; double time;
  dt_pose body; dt_vec3 velocity; dt_wheel wheel[4];
  dt_pose camera; float camera_fov_deg;
  float speed_kmh, rpm, engine_load; int32_t gear;
  float underbody_depth, suction; float rumble_low, rumble_high;
} dt_frame;

typedef struct { int32_t tx, tz; uint32_t version; uint8_t lod;
  const float* height; const uint8_t* surface; } dt_tile;   /* 33x33 heights; 33x33x4 material, wetness, compaction, rut */
typedef struct { dt_vec3 pos; float radius; dt_quat rot; uint8_t material, wetness; } dt_clod;
typedef struct { dt_vec3 pos, vel; float amount, size; uint8_t kind; } dt_spray;  /* emitters for this frame */
typedef struct { dt_vec3 pos, radii; dt_quat rot; } dt_rock;
typedef struct { const char* id; const char* group; float value, min, max; } dt_tunable;

/* Functions returning int without a count: 1 = success, 0 = failure, see dt_last_error. */
int         dt_api_version(void);
const char* dt_last_error(void);
dt_sim*     dt_create(const dt_config*);
void        dt_destroy(dt_sim*);
int         dt_start(dt_sim*);                        /* own thread, real time */
void        dt_stop(dt_sim*);
void        dt_step(dt_sim*, int ticks);              /* only while stopped */
void        dt_set_input(dt_sim*, const dt_input*);
int         dt_get_frame(dt_sim*, dt_frame*);         /* interpolated to now; latest tick while stopped */
int         dt_take_tiles(dt_sim*, dt_vec3 viewer, dt_tile* out, int max);  /* valid until the next call */
int         dt_get_clods(dt_sim*, dt_clod* out, int max);
int         dt_get_spray(dt_sim*, dt_spray* out, int max);
int         dt_get_rocks(dt_sim*, dt_rock* out, int max);
float       dt_ground_height(dt_sim*, float x, float z);
void        dt_render_audio(dt_sim*, float* interleaved_stereo, int frames, int sample_rate);
int         dt_tunable_count(dt_sim*);
int         dt_get_tunable(dt_sim*, int index, dt_tunable*);
int         dt_set_tunable(dt_sim*, const char* id, float value);
int         dt_record(dt_sim*, const char* path);     /* NULL stops */
int         dt_replay(dt_sim*, const char* path);
uint64_t    dt_state_hash(dt_sim*);

#ifdef __cplusplus
}
#endif

#endif
