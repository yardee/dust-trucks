/* Metres, seconds, kilograms, newtons, radians. Right-handed, Y up, -Z forward.
 * Positions, velocities and rotations are in world space; a rotation turns the part's own axes
 * (-Z forward, +X right, +Y up) into world axes.
 *
 * Threads: use a dt_sim from one host thread. The only exception is dt_render_audio, which belongs to one
 * audio thread and may overlap any call except dt_destroy, so stop the audio before destroying.
 * dt_api_version and dt_last_error may be called from any thread. The core never calls the host.
 *
 * Pointers in structs filled by the core belong to the core. Strings passed in are copied.
 */
#ifndef DT_API_H
#define DT_API_H

#include <stdint.h>

#define DT_API_VERSION 1

#ifdef __cplusplus
extern "C" {
#endif

/* Values of every `material` field, in the order of data/materials.json. */
enum { DT_MATERIAL_SAND = 0, DT_MATERIAL_WET_MUD = 1, DT_MATERIAL_FIRM_MUD = 2, DT_MATERIAL_GRAVEL = 3,
       DT_MATERIAL_COUNT = 4 };
/* Values of dt_spray.kind: droplets of wet soil, dry dust, clear water. */
enum { DT_SPRAY_MUD = 0, DT_SPRAY_DUST = 1, DT_SPRAY_WATER = 2 };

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

/* The pose is the wheel centre with the axle along the part's X. pose.rot already contains steering, camber
 * and spin; the angles are given again for parts that only steer or only spin. steer_angle + = right,
 * spin_angle grows when rolling forward. */
typedef struct {
  dt_pose pose; float spin_angle, steer_angle, compression;
  float slip_speed, sinkage, load, tread_fill, water_depth; uint8_t material, contact;
} dt_wheel;

typedef struct {
  uint64_t tick; double time;
  dt_pose body; dt_vec3 velocity;    /* of the centre of mass */
  dt_wheel wheel[4];                 /* front left, front right, rear left, rear right */
  dt_pose camera; float camera_fov_deg;  /* looks along its -Z; the angle is vertical, whatever the aspect ratio */
  float speed_kmh, rpm, engine_load; int32_t gear;
  float underbody_depth, suction; float rumble_low, rumble_high;
} dt_frame;

/* 33 x 33 samples at every lod, so the spacing and the extent double with each: spacing = 0.05 * 2^lod,
 * extent = 32 * spacing. Sample [j * 33 + i] lies at x = (tx * 32 + i) * spacing, z = (tz * 32 + j) * spacing;
 * the last row and column repeat the first of the next tile. Heights are world Y of the soil without
 * standing water. Surface bytes are the material and then three amounts from 0 = none to 255 = full. */
typedef struct { int32_t tx, tz; uint32_t version; uint8_t lod;
  const float* height; const uint8_t* surface; } dt_tile;   /* 33x33 heights; 33x33x4 material, wetness, compaction, rut */
typedef struct { dt_vec3 pos; float radius; dt_quat rot; uint8_t material, wetness; } dt_clod;
typedef struct { dt_vec3 pos, vel; float amount, size; uint8_t kind; } dt_spray;  /* emitters for this frame */
typedef struct { dt_vec3 pos, radii; dt_quat rot; } dt_rock;
typedef struct { const char* id; const char* group; float value, min, max; } dt_tunable;

/* Functions returning int without a count: 1 = success, 0 = failure, see dt_last_error. */
int         dt_api_version(void);
const char* dt_last_error(void);                      /* of the calling thread; valid until its next dt_* call */
dt_sim*     dt_create(const dt_config*);              /* NULL on failure */
void        dt_destroy(dt_sim*);                      /* also stops; NULL is allowed */
int         dt_start(dt_sim*);                        /* own thread, real time */
void        dt_stop(dt_sim*);
void        dt_step(dt_sim*, int ticks);              /* only while stopped */
void        dt_set_input(dt_sim*, const dt_input*);
int         dt_get_frame(dt_sim*, dt_frame*);         /* interpolated to now; latest tick while stopped */
/* Nearest first, only new or changed tiles, in rings of 15, 30, 60 and 120 m around the viewer. A tile farther away than
 * 1.5 times the radius of its ring is forgotten and comes again when the viewer returns. A change that the last level
 * has not shown yet still comes from there, for hosts that keep a map of the distance.
 * The data stays valid until the next dt_take_tiles. */
int         dt_take_tiles(dt_sim*, dt_vec3 viewer, dt_tile* out, int max);
int         dt_get_clods(dt_sim*, dt_clod* out, int max);
int         dt_get_spray(dt_sim*, dt_spray* out, int max);
int         dt_get_rocks(dt_sim*, dt_rock* out, int max);
float       dt_ground_height(dt_sim*, float x, float z);
void        dt_render_audio(dt_sim*, float* interleaved_stereo, int frames, int sample_rate);
int         dt_tunable_count(dt_sim*);
int         dt_get_tunable(dt_sim*, int index, dt_tunable*);  /* id and group stay valid until dt_destroy */
int         dt_set_tunable(dt_sim*, const char* id, float value);
int         dt_record(dt_sim*, const char* path);     /* NULL stops */
/* Only while stopped. Returns at once with the sim reset to the start of the recording; dt_step or dt_start
 * then plays it. Input and tunables come from the recording until it ends, those from the host are ignored. */
int         dt_replay(dt_sim*, const char* path);
uint64_t    dt_state_hash(dt_sim*);

#ifdef __cplusplus
}
#endif

#endif
