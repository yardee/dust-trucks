# Muddy Forest (Milestone 3) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A 2 × 2 km muddy forest with fords, real puddles, and trees and logs that stop the truck, driven freely from a start menu, with circuit, gates and restart ready for the race.

**Architecture:** The core builds the landscape at load from one hand-written JSON file. Water is a fixed level that belongs to the world. The C interface goes to version 2 once, early, so that core and shell work can run side by side. The Godot shell gets a menu around today's drive scene.

**Tech Stack:** C++20 core, C ABI, Godot 4.8 with godot-cpp; Blender and Python 3.13 only for tree models.

**Spec:** `docs/superpowers/specs/2026-12-29-dust-trucks-design.md`, sections 2, 7, 9, 11, 12 (step 3) and 13.

## Global Constraints

- All constraints of `2026-12-29-test-area.md` stay in force. Everything works with the stand-in truck; contact shapes come from `data/vehicles/*.json`, never from a mesh.
- **The dry test area keeps driving exactly as it does.** `test_area.json`, `materials.json` and `race_truck.json` stay byte-identical, and new sliders exist only in worlds with water, because recordings are refused when a file or the slider table differs (`core/src/sim/session.cpp:76-83`).
- **Upscaling belongs to `2026-12-29-truck-look.md`, Tasks 1–3** (below: the look plan); all interface changes belong here. Only Task 8 waits for the chosen mode. New objects follow its rules: a reused instance gets `instance_teleport`, a MultiMesh place keeps its object, widths come from `pixel_angle`. No SDFGI, SSAO, SSIL, SSR or volumetric fog.
- Every new class of the shell gets its line in `register_types.cpp` and every new shell test its line in `hosts/godot/test.sh`; the file lists do not repeat this, and parallel tasks keep both lines.
- Assets allow non-commercial sharing and are listed in `THIRD_PARTY.md`. Processed ones are committed under `assets/forest/`: no file over 40 MB, 100 MB in total, no Git LFS.

## Review Focus

1. The truck hits a trunk at any speed, wedges between two, or is reset beside one. (Task 7)
2. The ground is restored: old ruts stay in the distance, or old recordings no longer play. (Task 2)
3. Every rut makes the shell upload the whole distant map, and the picture stutters. (Task 4)
4. A change of the layout leaves deep mud without a way round, or a trunk on a track. (Tasks 6 and 7)
5. Menu, ride, menu, ten times: memory grows, sound hangs, something leaks. (Task 12)

## File Structure

| Path | Responsibility |
|---|---|
| `core/src/world/` | `world.*` (abstract, search grid), `test_area.*` (today's code), `landscape.*`, `track.*`, `puddles.*`, `scatter.*` |
| `core/src/water/`, `core/src/vehicle/solid_contact.*` | forces of water; body against trunks, stumps and logs |
| `core/tests/` | `test_world.cpp`, `test_water.cpp`, `test_forest.cpp`, `data/` with the pinned recording |
| `data/` | `worlds/forest.json`, `worlds/test_area_wet.json`, `water.json`, `catalog.json` |
| `hosts/godot/src/` | `dt_far_map.*`, `dt_trees.*`, `dt_undergrowth.*`, `dt_sun_map.*` |
| `hosts/godot/project/` | `scenes/shell.tscn` with menu, pause and settings; shaders for water, trees and light |

---

### Task 1: Pin today's behaviour, one call for the ground

**Files:** Create `core/src/world/test_area.*`, `core/tests/test_world.cpp`, `core/tests/data/test_area_v1.rec`. Modify `world.*`, `core/src/soil/soil_field.*`, `core/src/sim/ground_view.*`, `simulation.*`, `core/src/vehicle/vehicle.cpp`, terrain sources in the tests.

**Interfaces – Produces:**

```cpp
constexpr float kDry = -1e9f;
struct Ground { float height, loose, moisture, water; uint8_t material, cover; };  // water: world Y of the level or kDry
struct TerrainSource {                                   // replaces the four separate calls
  virtual ~TerrainSource() = default;
  virtual Ground at(float x, float z) const;
  virtual void fill(int cx, int cz, int nx, int nz, int step, Ground* out) const;  // cells, row by row
};
struct Start { Vec3 pos; float heading; };
class World : public TerrainSource {                     // abstract
  virtual std::span<const Rock> rocks() const = 0;
  virtual Start start() const = 0;
  virtual bool has_water() const { return false; }
  float width() const, length() const;                   // centred on the origin
};
std::unique_ptr<const World> load_world(const std::string& path, const Materials&, uint32_t seed);
```

- First, after pending core work is merged, record 45 s with mud, rocks, crests and a reset. The test holds its hash, which changes only in a commit of its own after a deliberate change of the physics. The `dt_run` script that made it lies beside it, because a changed data file or slider list needs a new recording, not only a new hash.
- `TestArea` keeps today's code; `load_world` picks the class by the optional key `"kind"`.
- `Cell.water` becomes the height of the level above the firm base, 0 = none; standing depth is `max(0, water - loose)`, also for today's two readers (`vehicle.cpp:217`, `ground_view.cpp:63`). The base never moves, so this costs no memory, and a rut dug below the level fills by itself.

- [ ] Failing tests: `old_recording_keeps_its_hash`, `fill_equals_at_bit_for_bit` (10 000 random blocks), `waking_an_untouched_tile_stays_cheap` (≤ 25 µs).
- [ ] Commit `Ask for the ground in one call and pin the test area`.

### Task 2: C interface version 2 and restart

**Files:** Create `core/src/tire/solid.h`. Modify `core/include/dt/dt_api.h`, `core/src/sim/*`, `core/src/game/drive_input.h`, `input_shaper.*`, `core/src/world/world.h`, `hosts/headless/conformance.c`, `hosts/godot/src/dt_host.*`, `scripts/controls.gd`, `hosts/unreal/README.md`, `test_api.cpp`, `test_sim.cpp`.

**Interfaces – Produces**, the only interface change of this plan:

```c
#define DT_API_VERSION 2
enum { DT_COVER_BARE = 0, DT_COVER_TRACK = 1, DT_COVER_VERGE = 2, DT_COVER_GRASS = 3, DT_COVER_NEEDLES = 4, DT_COVER_MOSS = 5 };
enum { DT_SOLID_TRUNK = 0, DT_SOLID_STUMP = 1, DT_SOLID_LOG = 2 };

/* dt_input, at its end: */  uint8_t to_track, to_start;      /* held state, like reset */
/* dt_tile, at its end:  */  const float* water;              /* 33x33, level minus soil, negative = dry; NULL without water */
/* dt_frame, at its end: */  float water_level, hull_water;   /* world Y; m of the hull below it, 0 = dry */
                             uint8_t low_range, diff_lock;

typedef struct { const char* world; const char* vehicle; uint32_t seed;
  float width, length; dt_pose start; uint8_t has_water, has_cover; int32_t tracks; } dt_world;
typedef struct { dt_vec3 pos; float heading, half_width; uint8_t firm; } dt_route_point;
typedef struct { dt_vec3 pos; float heading, width; } dt_gate;
typedef struct { dt_vec3 a, b; float radius_a, radius_b; float height;   /* of the whole tree; 0 = no crown */
  uint32_t look; uint8_t kind, species; } dt_solid;                       /* tapered capsule */

int dt_get_world(dt_sim*, dt_world*);
/* Untouched ground on any grid, row by row, also outside the area. Any output may be NULL. */
int dt_get_ground_map(dt_sim*, float x0, float z0, float spacing, int nx, int nz,
                      float* height, uint8_t* surface, uint8_t* cover, float* water);
int dt_get_solids(dt_sim*, int first, dt_solid* out, int max);            /* 0 at the end */
const char* dt_track_name(dt_sim*, int track);                            /* 0 is the circuit, the others are bypasses */
int dt_get_route(dt_sim*, int track, int first, dt_route_point* out, int max);
int dt_get_gates(dt_sim*, dt_gate* out, int max);
int dt_restart(dt_sim*);   /* only while stopped: same world and vehicle at tick 0 on untouched ground; tunables and view stay */
```

Behind it, filled by Tasks 6 and 7:

```cpp
struct Solid { Vec3 a, b; float radius_a, radius_b, height; uint32_t look; uint8_t kind, species; };   // solid.h, beside rock.h
struct RoutePoint { Vec3 pos; float heading, half_width; bool firm; };
struct Route { std::string name; std::vector<RoutePoint> points; };      // one point every 2 m
struct Gate { Vec3 pos; float heading, width; };
// World, all empty unless overridden: virtual std::span<const Route> routes() const; ... gates() const; std::span<const Solid> solids() const;
```

- The test area has no tracks, gates or solids and returns 0 for them. Without a track `to_track` does what the first press of `reset` does.
- A `dt_sim` may now move to another host thread as long as calls do not overlap, for loading on a worker.
- Restart builds a new `Simulation` around the kept world and begins a new history; a recording that is being written is closed first. `GroundView::restart` marks every last-level tile that shows a changed patch to be sent again; today it forgets them, so far ruts would stay (`core/src/sim/ground_view.cpp:46-58`). The view is restored by a recorded press of `next_camera`.
- Recordings are written as version 2 with the new buttons and read as version 1 or 2.
- `controls.gd` loses its own count of low range and lock. Ride mode, clock and ghost come with the race step.

- [ ] Failing tests: `restart_equals_a_fresh_sim` (hash after 10 s), `restart_sends_every_rutted_far_tile_again`, `restart_keeps_tunables_and_view_in_a_replay`, `restart_is_refused_while_running`, `ground_map_equals_the_tiles_of_the_last_level`, `version_1_recording_still_plays`, `to_start_takes_position_and_heading`, `sim_moves_between_threads`, `frame_reports_low_range_and_lock`.
- [ ] Commit `Extend the C interface for large worlds and restart`.

### Task 3: Water, puddles and the wet test area

**Files:** Create `core/src/water/*`, `core/src/world/puddles.*`, `test_water.cpp`, `data/water.json`, `data/worlds/test_area_wet.json`. Modify `test_area.*`, `vehicle.*`, `simulation.*`, `ground_view.*`, `core/src/audio/synth.*`, `core/src/sim/runtime.*` (`AudioLink` carries every value of `AudioState` by hand).

**Interfaces – Produces:**

```cpp
struct Wetted { float width, height, radius; Vec3 at, velocity; float shelter; };   // height = immersed, shelter 0..1
Vec3 wheel_force(const WaterParams&, const Wetted&, double mass, double dt);
struct HullForce { Vec3 force, moment; float depth; };
HullForce hull_force(const WaterParams&, const VehicleParams&, const Body&, const SoilField&, double dt);
class Puddles { public: Puddles(std::vector<Puddle>); void apply(float x, float z, Ground&) const; };  // 8 m blocks
```

| Part | Rule | Start value |
|---|---|---|
| Wheel drag, 960 Hz | ½ · 1000 · Cd · width · immersed height · v² / (1 + (v / 12)²); rear wheels in the front track half | Cd 0.7 |
| Wheel lift; buoyancy | share of that pressure, fading in over 10 cm; immersed volume | 0.25; 1 |
| Hull, 240 Hz | buoyancy in 12 columns from the floor up; drag as above on the front area | 30 % of the volume; Cd 0.8 |
| Washing | empties the tread, given to the soil so that mass is kept | 3 per second |

- Estimates for tuning, all sliders of the group `water`. No drag takes more than 2 % of the speed in one step. `water.json` enters the fingerprint only of worlds with water.
- A puddle is a real hollow: ellipse of 0.6–3 m with a ragged rim, 2–9 cm deep, level 5 mm below the lowest point of its rim. It never drains.
- `test_area_wet.json` is the test area plus `"puddles"` (one per 10 m of lane, none on sand) and `"ford"` (14 m long, 0.35 m deep, on the flat straight).
- The camera stays above the level. The splash sound uses the existing mud volume.

- [ ] Failing tests: `dry_world_has_no_water_sliders_and_keeps_its_hash`, `puddle_level_is_flat_and_below_its_rim`, `rut_below_the_level_fills`, `puddle_5_cm_at_100_kmh_pulls_0_5_to_1_kn_per_front_wheel`, `ford_passes_at_80_and_15_kmh`, `truck_floats_in_1_2_m_and_reset_frees_it`, `ford_empties_a_full_tread` (≤ 20 % after its 14 m at 50 km/h), `mass_is_kept_while_washing` (0.1 %), `splash_is_heard_and_never_clips`.
- [ ] Commit `Add standing water with real puddles and a ford`.

### Task 4: The shell learns the world from the core

**Files:** Create `dt_far_map.*`, `tests/test_world.gd`. Modify `dt_terrain.*`, `dt_host.*`, `main.gd`, `roadside.gd`, the ground and roadside shaders, `tests/old_ground_check.gd`, `tools/play.sh`.

**Interfaces – Produces:** `DtFarMap::load(DtHost*)` (callable on a worker), `store(const dt_tile&)`, `upload(int most_pages)`; options `--world=` and `--vehicle=`.

- The distant map becomes texture arrays with pages of 128 × 128 cells of 0.8 m and one shared row on each side, 21 × 21 for the forest. One `dt_get_ground_map` fills it; at most two changed pages go up per picture. Today the whole map does, twice a second (`hosts/godot/src/dt_terrain.cpp:351-360`), here 52 MB each time.
- The far mesh is split into 8 × 8 parts with real boxes and drops the relief of the materials beyond 250 m. A fixed ring at 32 m spacing continues the ground from 1 to 6 km. Today nobody would see it: the camera ends at 3 000 m and the fog of 0.0028 per metre leaves 6 % of the contrast at 1 km. In worlds with cover `main.gd` therefore sets the far plane to 6 500 m and starts with a fog of 0.0008, judged by picture.
- Four places read today's map as one texture and move to the pages or to an image from `dt_get_ground_map`: `untouched` and `DtSpray.set_ground` (`main.gd:213-223`), `roadside.gd:32`, `old_ground_check.gd:73`.
- Usual wetness comes from the untouched map instead of the shader constant. `DtRoadside` stays for worlds without cover. With `--replay` the scene is built from `dt_get_world` after `dt_replay`.

- [ ] Failing tests in `test_world.gd`: far map equals `dt_get_ground_map` at 1000 points; a synthetic 2 × 2 km area loads in ≤ 1 s and uploads ≤ 350 kB per picture while driving; a replay opens the world it was recorded in, tested with a renamed copy of the test area, because the wet one comes from Task 3 at the same time.
- [ ] Check: pictures of the test area look the same as before, also at the seam at 120 m.
- [ ] Commit `Read worlds of any size through the interface`.

### Task 5: Water surface in the shell (needs 3 and 4)

**Files:** Create `shaders/water.gdshader`. Modify `dt_terrain.*`, `dt_far_map.*`, `dt_spray.*`, `dt_dirt.*`, `ground.gdshaderinc`, `tests/test_dirt.gd`.

- Tiles with water are drawn a second time with the same grid at the level, blended, clear below 3 cm and darker with depth. Far water uses the map.
- Reflection only in the water shader: 12 steps through the depth picture, then the sky. Up to 16 rings and one bow wave per wheel move on it.
- In worlds with water the painted puddles are off, the side splash of `DtSpray` uses `water_depth` instead of `puddle()`, and dirt below the level is washed off. Once the user prefers the wet test area, the painted code is deleted.

- [ ] Failing tests in `test_dirt.gd`: wheels splash in a real puddle and not beside it; a ford leaves ≤ 30 % of the mud below its level; the dry area splashes as before.
- [ ] Check: pictures of puddle, filled rut and ford; GPU median rises by ≤ 0.5 ms in the ford.
- [ ] Commit `Draw standing water`. **The user drives the wet test area** and judges pull and splash.

### Task 6: The forest landscape

**Files:** Create `track.*`, `landscape.*`, `data/worlds/forest.json`, `test_forest.cpp`. Modify `world.cpp`, `simulation.*`, `ground_view.cpp`, `hosts/headless/dt_run.cpp`.

**Interfaces – Consumes:** `Puddles` of Task 3, as its last step. **Produces:**

```cpp
class Track { public: Track(std::string id, std::vector<Knot>, bool closed); float length() const;
  RoutePoint at(float metre) const; struct Near { float metre, side; }; std::optional<Near> near(float x, float z, float reach) const; };
class Landscape : public World { public: Landscape(const Json&, const Materials&, uint32_t seed);
  std::span<const Route> routes() const override; std::span<const Gate> gates() const override; };   // routes sampled from its tracks
RoutePoint firm_point_near(const World&, const Vec3& at, float heading);   // used by to_track
```

- **No generator script and no height files.** At load the core bakes a 1025 × 1025 raster of 2 m from `forest.json`, smooths it with a cubic B-spline and adds lanes, ruts, pits and hollows at 5 cm. Noise uses integer hashes and polynomials only. `kLandscapeRevision` enters the fingerprint and is raised with every change of this code.
- Hills span 45 m. Fords and basins fix their height first; then the profile along tracks is limited to 12 % (stony climb 22 %) by passes in both directions, smoothed over 40 m and blended out over 12 m to each side.
- Over the last 64 m the ground turns into firm hills up to 150 m high that continue outside the area. `cover` serves the picture only; `VERGE` is the 3 m beside a track.

**Layout** (x, z in metres; closed centripetal Catmull-Rom curve, checked by calculation: 4 486 m long, smallest radius 38 m, no two parts closer than 160 m):

Circuit: (0,615) (−10,475) (−65,330) (−65,165) (−120,20) (−285,−100) (−460,−185) (−660,−310) (−725,−495) (−570,−705) (−365,−770) (−145,−705) (45,−570) (255,−515) (460,−420) (570,−255) (530,−65) (475,180) (515,365) (440,530) (275,660) (100,750) (10,715). Lane 5.5 m, at the start 12 m for 50 m. Bypasses 4 m.

| Metre of the circuit | What | Way round and its length against the circuit |
|---|---|---|
| 462 | ford A, 0.35 m, gravel bed, 12 m long | this is the easy ford |
| 890–950 | wet mud, 0.45 m | (−120,20) (−230,50) (−410,20) (−550,−80) (−620,−210) (−660,−310), 1.14 × |
| 1457–1723 | stony climb, +32 m, 800 half-buried rocks of 10–50 cm | – |
| 2150–2195 | firm mud, 0.4 m | (−365,−770) (−285,−860) (−125,−870) (0,−760) (45,−570), 1.40 × |
| 2500–2750 | sand, 0.25 m | – |
| 3008–3098 | marsh meadow, bog 0.35 m with pools | (460,−420) (590,−390) (690,−290) (690,−150) (620,−70) (530,−65), 1.56 × |
| 3486 | ford B, 0.55 m | (530,−65) (610,20) (690,170) (650,300) (515,365), ford 0.25 m, 1.31 × |

The backwater is one level along z = 165 from x = −770 to 770, 10–14 m wide and up to 1.2 m deep away from the three fords. Gates at metres 0, 220, 540, 1270, 1440, 1740, 1925, 2420, 2640, 2835, 3249, 3705, 3950, 4220, each 30 m wide, never beside a bypass; the one at 2640 keeps the driver in the sand.

- The loader names key and reason and refuses a zone deeper than 0.3 m without a bypass, a bypass that does not join on both sides, a gate inside such a deep zone or beside a bypass (where the bypass begins or ends it may stand, as at 3249), and a start that is not firm and level.
- Route points outside zones, fords and rocks are `firm`. `to_track` puts the truck on the nearest one, along the route direction closer to its own.
- `dt_run`, which knows only `test_area` today, gets `--world` and a world for each built-in drive, the control `route=<track>`, which follows a route and slows down for curves, and the drive `forest_lap`, whose recording all measuring uses.

- [ ] Failing tests: `every_key_of_the_forest_file_is_checked`, `circuit_is_4_to_5_km_and_grades_hold`, `every_deep_zone_has_a_longer_way_round` (≥ 1.1 ×, ≥ 3.2 m clear, loose ≤ 0.12 m), `fords_have_their_depth` (± 3 cm), `firm_points_within_20_m_of_every_zone`, `leaving_the_area_is_safe`, `forest_is_created_in_1_5_s` (≤ 100 MB), `ground_map_of_the_area_in_0_7_s`, `waking_an_untouched_tile_costs_at_most_80_us`, `force_ripple_1000_m_from_the_origin` (3 %), `replay_with_1_and_8_threads_gives_same_hash`.
- [ ] Commit `Add the forest landscape with its circuit`. **The user drives the bare forest.**

### Task 7: Trees, stumps and logs that stop the truck

**Files:** Create `scatter.*`, `solid_contact.*`. Modify `world.*`, `core/src/tire/tire.*`, `vehicle.*`, `core/src/game/camera.*`, `simulation.*`, `test_forest.cpp`, `test_vehicle.cpp`, `test_tire.cpp`.

**Interfaces – Consumes:** `Solid` and `World::solids` of Task 2. **Produces**, and `step_tire` and `Vehicle::step` take a `std::span<const Solid>` after the rocks:

```cpp
void World::near(const Vec3& at, double reach, std::vector<Rock>&, std::vector<Solid>&) const;   // 16 m grid, in index order
Start World::free_spot(const Start& wanted) const;   // nearest place where the truck touches no solid
void strike_solids(Body&, const VehicleParams&, std::span<const Solid>, double dt, UnderbodyLoad&);
```

- Trees come from the seed at load: one candidate per 4 × 4 m, kept by density (≤ 350 per hectare in closed forest, 100–150 at edges, 0–20 in meadows), at most 120 000. Trunks reach 6 m up, radius 8–35 cm; none within 1.2 m of a lane, in water or in mud pits. Logs of 3–9 m and stumps of 0.3–0.7 m are placed in `forest.json`. Nothing breaks. Thinner stems and undergrowth are picture only.
- Wheels use the ray method of rocks against capsules. The body gets a new contact: that of rocks is a spring limited to 250 kN (`core/src/vehicle/body.cpp:296`), which needs about 3 m to stop 2 000 kg from 100 km/h. Two boxes, today's hull and one above it up to the roof, 0.1 m narrower than the truck on each side, sweep in steps of ≤ 5 cm; the side that was hit is remembered and an impulse removes the closing speed (bounce 0.1, friction 0.45). Rocks keep today's contact.
- `near` returns rocks in file order, so hashes of the test area stay. Solids enter the hash as one fingerprint, only when there are any. All resets go through `free_spot`. The chase camera moves closer when a trunk hides the truck.

- [ ] Failing tests: `trunk_is_never_passed` (radius 15 cm; 20, 80 and 150 km/h; nose, corner, wheel, side: penetration ≤ 10 cm, kinetic energy never rises), `wedged_between_two_trunks_stays_calm` (10 s of full throttle, spin ≤ 1 rad/s), `log_30_cm_is_driven_over_at_15_kmh`, `reset_beside_a_tree_is_free`, `no_solid_blocks_a_track` (half width + 1 m), `near_costs_at_most_5_us` (120 000 solids), `camera_sees_the_truck_past_a_trunk`.
- [ ] Commit `Let trees, stumps and logs stop the truck`.

### Task 8: Grey-box forest and the performance gate

**Files:** Create `dt_trees.*`, `shaders/tree.gdshader`, `tests/test_trees.gd`. Modify `main.tscn`, `main.gd`, `measure.gd` (`--without=trees,plants,water,sunmap`).

**Interfaces – Consumes:** `dt_get_solids`; upscaler and `--csv` of the look plan. **Produces:** `DtTrees::set_model(int species, int step, Ref<Mesh>)`.

Trunks and crown cards are made in code, so that speed is settled before any model is prepared. **The GPU budget is tight:** the look plan may use 11 of 13 ms in the worst mud, while trees (2.5), plants (1) and water (0.5) are planned at 4 ms. The missing 2 ms must come from the computed shadows of Task 9 or from render scale 0.5. Estimated for a view into closed forest:

| Step | Distance | Triangles per tree | Trees in view |
|---|---|---|---|
| 0 | 0–25 m | 8 000 | 17 |
| 1 | 25–70 m | 2 500 | 117 |
| 2 | 70–180 m | 300, opaque trunk and 3–5 cards | 750 |
| 3 | 180–600 m | 4, picture card from 8 directions | 9 000 |

- Farther away the far mesh shows closed crowns. One MultiMesh per chunk, species and step; chunks of 16, 32, 64 and 128 m. Steps 2 and 3 are filled at load, 0 and 1 come from a pool, at most two chunks per picture.
- Steps change by a dither pattern in the shader over 10 % of the distance; Godot's own fading would move trees into the transparent pass. Leaves use alpha scissor. Only steps 0 and 1 move in the wind. Until Task 9 trees cast real shadows within 40 m.

- [ ] Failing tests: every trunk stands on its solid within 2 cm; each tree is drawn in one step, or two while it changes; ≤ 1 500 draw calls.
- [ ] **Gate**, one minute each on `forest_lap` and in the worst mud, 3024 × 1834 output: GPU ≤ 13 ms and CPU ≤ 12 ms in 99 % of pictures; trees on minus off ≤ 2.5 ms. If it fails, cut in this order: step 3 inside closed forest, density in step 2, render scale 0.59, then 0.5. Never mud, ruts or spray. If only the worst mud fails, repeat the gate after Task 9.
- [ ] Commit `Draw the forest in grey` with the numbers in the message. **The user drives it and decides how dense it should feel.**

### Task 9: Shadows of the forest, computed once

**Files:** Create `dt_sun_map.*`, `shaders/light.gdshaderinc`, `tests/test_sun_map.gd`. Modify the shaders of ground, tree, roadside, truck, rock, clod and spray; `main.tscn`, `main.gd`.

**Interfaces – Produces:** `DtSunMap::build(DtHost*, const Vector3& to_sun)` on a worker, giving `sun_ground` (4096², share of sun), `shadow_top` (2048², height below which a column lies in shadow) and `sky_open` (1024², share of open sky).

- The sun never moves, and at its 17° an 18 m tree throws a shadow of 59 m. `sun_at(vec3)` and `sky_at(vec3)` in `light.gdshaderinc` are the only readers.
  - Sky light and reflections: multiply `AO`, which Godot applies to both. `IRRADIANCE` and `RADIANCE` do not multiply, they replace, so they stay with the look plan's truck in the water. The factors of its `truck_shade.gdshaderinc` join the same product.
  - Direct light: a shader with its own `light()` loses Godot's whole light formula. Try first without: Godot 4.8 multiplies direct light by `mix(1, AO, AO_LIGHT_AFFECT)` without limiting the latter, so `AO ≤ 0.98` and `AO_LIGHT_AFFECT = (1 − wanted) / (1 − AO)` give any wanted factor, including today's 0.35. If that shows errors, write `light()` with the same Burley and GGX terms and compare pictures.
- Real-time shadows then hold truck, near ruts, rocks, clods and trunks within 25 m: two splits, 55 m.

- [ ] Failing tests: a single tree on flat ground shades a strip in the right direction and length (± 1 m); open meadow is fully lit; ready in ≤ 2 s.
- [ ] Check: the test area looks the same as before; GPU 99 % falls against Task 8.
- [ ] Commit `Compute the shadows of the forest at load`.

### Task 10: Forest floor and undergrowth

**Files:** Create `dt_undergrowth.*`, `scripts/undergrowth.gd`, `tests/test_undergrowth.gd`. Modify `ground.gdshaderinc`, `soil.gdshaderinc`, `main.tscn`, `main.gd` (one call in `_load`).

- The ground picture mixes needles, moss and grass by `cover`; ruts and loose soil always win over it.
- Plants come from a hash of their place as in `DtRoadside::scatter`, in 16 m chunks filled on a worker. Grass 8 per m² to 15 m, 4 to 35 m, cards at 0.5 to 80 m; ferns, bushes and branches to 60 m, densest in the verge. No real shadows. Today's tufts are used until models arrive. Plants bend away from the truck as today.

- [ ] Failing tests: nothing grows on a track, in water or in a rut deeper than 5 cm; ≤ 500 000 triangles in view at ten places.
- [ ] Check: plants on minus off ≤ 1 ms GPU in 99 % of pictures on `forest_lap`.
- [ ] Commit `Cover the forest floor`.

### Task 11: Real trees, logs and rocks

**Files:** Create `tools/make_forest_assets.py`, `assets/forest/*`. Modify `dt_trees.*`, `dt_undergrowth.*`, `main.gd`, `THIRD_PARTY.md`.

**Interfaces – Consumes:** the downloads below. **Produces:** one `.glb` per species with nodes `<species>_<n>_step0..3`.

- Spruce first, on 100 m beside the start. **The user judges it from the driver's height before anything else is downloaded.** If it looks poor up close, build spruces in Blender from CC0 twig pictures of Poly Haven.
- The script runs Blender in the background: pictures reduced to 2K, large spruces (about 10 m in the pack) scaled 1.8–2.2 × to 18–22 m with `pine_bark` on the trunk, logs and stumps 6 000 / 1 500 / 300 triangles, rocks 3 000 / 800 / 150.
- The packs are heavier than the table of Task 8: by their pages a large fir has about 13 000 triangles, a large pine 11 800 / 6 600 / 3 200 and a card of 16, a birch 7 600–20 600 with no card named. So steps 0 and 1 come from the pack's second and third step, still too heavy ones thinned by whole twigs with the rest enlarged; step 2 is built new from trunk and baked cards, step 3 baked where missing.
- Files are read at run time with `GLTFDocument`, as the truck in the look plan. Mipmaps are made at load and keep the share of leaf in the alpha. All materials are shown once behind the loading screen.

- [ ] Failing tests: all nodes and steps exist with at most the triangles of Task 8; rocks and logs match the shapes of the core within 3 cm; without `assets/forest/` the grey forest appears; pictures take ≤ 400 MB of video memory.
- [ ] Check: gate of Task 8 again.
- [ ] Commit per species or group, e.g. `Add spruces`.

### Task 12: Start menu, pause and settings

**Files:** Create `data/catalog.json`, `scenes/shell.tscn`, `scripts/shell.gd`, `menu.gd`, `pause.gd`, `settings.gd`, `settings_page.gd`, `tests/test_menu.gd`. Modify `project.godot`, `main.gd`, `hud.gd`, `controls.gd`, `test_quit.gd`, `test_tools.gd` (both expect that Esc quits), `test_main.gd`, `test_loading.gd`, `test_api.cpp`.

**Interfaces – Produces:** `main.gd` with `signal left(exit_code: int)`, `pause()`, `resume()`; `shell.gd` holds either the menu or one instance of `main.tscn`.

- `catalog.json` lists order, Czech names and readiness: Písečné duny, **Bahnitý les**, Kamenitý kaňon; **Závodní speciál**, Lehká bugina, Těžký náklaďák; **Volně**, Závod; **Zkušební plocha** as a small extra. Bold ones are ready, the others are dimmed and say „připravuje se“.
- Loading: worker for `dt_create`, far map and sun map, main thread for the scene. A failure returns to the menu with the message. Leaving: stop the sound, wait until it is released as today, close the host, free the whole drive scene.
- Pause on Esc, Options, lost focus or a lost gamepad, not during replays, pictures or measuring: `dt_stop`, sound paused (the core goes on sounding while stopped), vibration off. Entries: Pokračovat, Vrátit na cestu, Přenést na start, Obnovit terén, Nastavení, Ovládání, Zpět do menu. Input counts again once all driving buttons were released.
- Settings and the last choice in `user://settings.json`: Hlasitost, Kvalita obrazu (three presets of render scale and plant distance), Rozmazání pohybu, Vibrace ovladače, Celá obrazovka, Zobrazit FPS.
- Cross confirms and circle goes back, which Godot does not map by itself. The reset moves from Create to D-pad down, because holding Create is reported to record a video on macOS.
- `--world --replay --shot --check --measure` skip the menu; without `--world` they open `test_area`.

- [ ] Failing tests: `every_ready_entry_of_the_catalog_opens` (core); in `test_menu.gd`: keyboard and gamepad reach every entry and back; „připravuje se“ cannot be started; ten rounds menu – ride – menu keep the number of nodes and, from the second on, video memory within 2 %; a broken world file returns to the menu with its message; nothing advances while paused; Obnovit terén returns in ≤ 1 s; the second start of the forest takes ≤ 5 s.
- [ ] Commit `Add the start menu, pause and settings`. **The user starts the game from the menu**, also with a DualSense.

### Task 13: Tuning drives and the groundwork for the race

**Files:** Modify `data/worlds/forest.json`, `data/water.json`, `test_forest.cpp`.

- Ready for the race step: circuit, ordered gates, firm points, start with heading, restart from untouched ground, fingerprint over every file of the world. **Not built here:** clock, countdown, passing of gates, penalty, ghost, best time, race display.

- [ ] Failing tests: `scripted_truck_completes_the_circuit_and_every_bypass` (no reset, every gate in order, lap 3–6 minutes), `each_mud_zone_is_passed_fast_and_traps_slow` (≥ 70 km/h passes, 10 km/h sticks in wet mud and marsh), `tick_stays_cheap_on_a_full_lap` (average ≤ 1.5 ms, 99 % ≤ 3 ms), `three_laps_on_different_lines_store_at_most_500_mb`, `restart_gives_the_same_lap_again` (same hash).
- [ ] Commit `Tune the forest drive`.

### Task 14: Measurement of the finished forest

- [ ] One-minute runs on the lap, in the worst mud and in the ford; then 15 minutes on mains power at a fixed 60 Hz, started from the menu, with a restart in the middle. Limits: CPU ≤ 12 ms and GPU ≤ 13 ms in 99 % of pictures, ≤ 0.1 % missed refreshes, no gap above 50 ms, memory beyond stored soil grows ≤ 100 MB in the last ten minutes.
- [ ] Write the numbers into section 13 of the design, commit `Record forest measurements`.

## Order

```
1 → 2 ─┬─ 3 (core: water) ─────┬─ 7 (core: solids) ─┬─ 8 ─ 9 ─┬─ 10 ─ 11 ──┬─ 13 → 14
       ├─ 6 (core: landscape) ─┤                    │         └─ 12 (menu) ┘
       └─ 4 (shell: worlds) ───┴─ 5 (shell: water) ─┘
```

- **At the same time without sharing files:** 3, 4 and 6 after 2, if 6 leaves `simulation.*`, `ground_view.cpp` and the puddles until 3 is merged. Then 5 (after 3 and 4) beside 7 (after 3 and 6). Then 12 beside 10: 12 waits for 9 because its loading builds the sun map, and of `main.gd` 10 needs only one line, added after 12 is merged. 11 changes `main.gd` too and follows both.
- **Files shared with the look plan**, which goes first in each: `dt_terrain.*` and the roadside (its Task 1), `main.gd` (its 2, 5 and 9) and the ground shaders (its 9) before Task 4; `dt_dirt.*` (its 7) before Task 5; `main.tscn` (its 9) before Tasks 8 and 9, whose two shadow splits replace its three. Tasks 1, 2, 3, 6 and 7 do not wait for it.
- **What the user gets, in order:** wet test area (3 + 5), bare forest (4 + 6), grey trees that stop the truck (7 + 8), menu (12), first real spruces (11), finished forest (13, 14).

## Needs the user

Tasks 1–10 need only driving and judging. Nothing is bought.

**Downloads for Task 11:**

| When | What | Licence | Size |
|---|---|---|---|
| first | [Realistic fir trees pack](https://sketchfab.com/models/f58e8b6d733e4b0586e5b7db847b89e7), Sketchfab login, glTF | CC BY 4.0 | 48.3 MB |
| first | Poly Haven texture `pine_bark`, 2K JPG, 4 maps | CC0 | 12.1 MB |
| after the spruce is accepted | [Pine trees pack](https://sketchfab.com/models/e1e9c07b8e2e445c943fec660beefba2), login, glTF | CC BY 4.0 | 42.6 MB |
| | [Five Birch trees pack](https://sketchfab.com/models/08fe5117138e4fdaa7ca440ef1201e07), login, glTF | CC BY 4.0 | 88.0 MB |
| | [Bush models pack](https://sketchfab.com/models/f2d9ffd3e6a94cf0b9464ccd66a4c2f8), login, glTF | CC BY 4.0 | 7.3 MB |
| | Poly Haven textures `forrest_ground_03` (12.8) and `forest_leaves_02` (5.4), 2K JPG, 4 maps each | CC0 | 18.2 MB |
| | Poly Haven models, glTF 2K: `fern_02` 3.4, `tree_stump_01` 11.4, `dead_tree_trunk` 11.3, `dead_tree_trunk_02` 13.4, `dry_branches_medium_01` 10.8, `rock_moss_set_01` 3.3, `rock_moss_set_02` 3.6 | CC0 | 57.1 MB |
| | **Total** | | **273.6 MB** |

Poly Haven pages are `https://polyhaven.com/a/<name>`. Its files need only a yes, those of Sketchfab the user's own login.

**Decisions** (the assumption holds until answered):

1. Does the wet test area replace the dry one as the default? Only after a yes.
2. Trees stop the truck hard and never break: yes.
3. Density of the forest: decided on the grey forest of Task 8.
4. Spruce, pine and birch, no oak and no beech: yes.
5. Up to 100 MB of processed models in the public repository: yes.
6. Escape, Options and lost focus pause the game: yes.

## Verified and estimated

- **Read in the code or calculated:** all cited places, the lengths of the layout, the upload size of the distant map, far plane and fog, the values of the water table (5 cm at 100 km/h give 680 N per front wheel).
- **Checked at the source on 29 December 2026:** licences, sizes and triangle counts of the Sketchfab packs, sizes of the Poly Haven files, how Godot 4.8 uses `AO`, `RADIANCE` and `IRRADIANCE` (`scene_forward_clustered.glsl`), its missing menu keys for cross and circle (`input_map.cpp`).
- **Estimated only:** water values, tree counts, triangles and distances, all GPU shares, load times, size of the processed models. Limits in tests are targets, not results. The way around `light()` was read in Godot's source, not tried. No tree model has been opened, and the Create button was not tried.
