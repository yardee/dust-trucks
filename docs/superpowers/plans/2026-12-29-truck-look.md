# Truck and Look (Milestone 2) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The test area is driven in a real truck model whose suspension visibly works, which carries mud with volume, stands in convincing light on wet mud, and leaves the GPU room for the forest.

**Architecture:** The core and `dt_api.h` stay untouched; everything here is picture. Blender turns the downloaded model into `truck.glb` and an engine-neutral `rig.json`. The Godot shell loads both at run time, places every part from `dt_frame`, and falls back to the present stand-in when anything is wrong. A temporal upscaler is chosen first, by picture and by cost.

**Tech Stack:** Godot 4.8 (Forward+, Metal), godot-cpp, GDScript, Blender 5.3 without a window, Python 3.13.

**Spec:** `docs/superpowers/specs/2026-12-29-dust-trucks-design.md`, sections 9, 10, 12 (step 2), 13 and 14. Closes Task 11 of `2026-12-29-test-area.md`.

## Global Constraints

- No change in `core/` or to `DT_API_VERSION`. New fields for water, plants or bulk ground belong to the forest plan. The driving stays as the user likes it: `data/vehicles/race_truck.json` is not edited and every recording keeps its `dt_state_hash`.
- `rig.json` and `truck.glb` contain nothing of Godot. Metres, truck axes (-Z forward, +X right, +Y up), origin in the centre of mass.
- The game never needs the model: without it the stand-in drives.
- Final budget at 3024 x 1834: CPU ≤ 12 ms and GPU ≤ 13 ms at the 99th percentile, ≤ 0.1 % missed refreshes at 60 Hz, no gap above 50 ms. **This milestone may use at most 11 ms of GPU** in the worst mud, because the forest comes next.
- No SSAO, SSIL, SDFGI, SSR or screen-space contact shadows: each makes the depth pass write normals too, which runs the expensive ground shader a second time.
- Shell tests run with `godot --headless`. A task that creates `tests/test_<name>.gd` also adds its `check` line to `hosts/godot/test.sh`; tasks running at the same time merge there, one line each. Anything that opens a window is run only when the user is not playing.
- Assets: licence permits non-commercial sharing, every change listed in `THIRD_PARTY.md`, no real brands on the truck.
- Comments: only a short "why". No AI attribution in commits.

## Review Focus

1. A missing, damaged or outdated model: the stand-in is built, one line says why, the game runs. (Task 5)
2. Full travel with full steering lock: joints stay together and no tyre cuts the body. (Tasks 5 and 6)
3. Flying mud or ground tiles that trail or flash under a temporal upscaler, because the shell gave them false motion. (Task 1)
4. The engine silently replaces the requested upscaler with another one, and a comparison measures the wrong thing. (Task 2)
5. Mud with volume that has holes, hangs in the air or shows a cut edge on the detailed model. (Tasks 7 and 8)

## What the downloaded model contains

The glTF archive is here: 2 717 517 bytes, SHA-256 `55edf5ff51dd48a5e2ca55ecf88d55d8d6eea198ef151e74f46a76bd768cccf1`. Measured from its vertices:

- 301 separate meshes, 133 048 triangles, two materials, texture coordinates, no textures, no skeleton. It faces -X.
- Wheelbase 434.37 units, tyre 130.8 x 48.7 units. With **scale 0.0067915** the wheelbase is exactly 2.95 m, the tyre 0.889 x 0.331 m and the hub at x = 1.007 m. The core has 0.92 x 0.32 m and 0.99 m. The body therefore needs **no shortening**; only the wheels are fitted, by 3.5 %. Nose at z = -2.17, tail at +2.21, roof 1.80 m above the ground.
- Independent arms in front, one solid rear axle on trailing arms, a coil-over and a second damper per wheel.
- **The belly is 0.60 m above the ground; the core drives with 0.40 m.** In mud the truck would float 20 cm above what holds it.
- **The front tyre (at 0.92 m) has 0.19 m of free way up; the core uses 0.22 m from rest** (rear 0.22 of 0.22 m).
- **The front arms are short:** about 0.46 m across and falling by 0.26 m at rest, while the wheel of the core moves straight up and down. Over the whole travel their length has to change by -12 to +13 %, that of the drive shafts by up to 15 %, that of the tie rods by up to 22 % with steering. If the ball joints, 0.28 m inside the wheel centre, turned with the hub, it would be up to 35 % and the arms would swing by 15 cm. Hence the kind `upright` in Task 4.
- Three parts on the right rear hub exist twice. No glass, no lamps, no cabin floor, openings between bonnet and cabin, a mark in the grille.

Mesh numbers in `scene.gltf`, read from size, place and pictures; the contact sheet of Task 6 confirms them:

| Part | Left | Right |
|---|---|---|
| lower arm / upper arm / tie rod | 73 / 80 / 64 | 192 / 175 / 100 |
| upright / drive shaft / stub axle | 75 / 41 / 114 | 117 / 115 / 116 |
| front coil-over / its spring / second damper | 74 / 254 / 190 | 286 / 285 / 194 |
| rear coil-over / its spring / second damper | 101 / 252 / 119 | 162 / 253 / 137 |
| lugs, carcass, rim, ring in front | 32, 31, 295, 6 | 224, 223, 198, 197 |
| lugs, carcass, rim, ring at the rear | 251, 250, 297, 225 | 284, 283, 296, 258 |
| fender in front / bedside | 299 / 287 | 300 / 288 |

Both sides in one mesh: trailing arms 52, upper rear links 159, rear axle 39, 42, 46. Bonnet 2, roof and doors 289, 290, 293, front bar 4, grille 3, frame 120, 122, 123, 130, 152. Duplicates to drop: 255, 256, 257.

## File Structure

| Path | Responsibility |
|---|---|
| `hosts/godot/project/scripts/picture.gd` | upscaler, scale, anti-aliasing, size of a pixel, what the engine really uses |
| `hosts/godot/project/scripts/sheet.gd` | crops of several pictures side by side |
| `hosts/godot/project/scripts/truck.gd` | places parts, blur, dirt, spray; no geometry |
| `hosts/godot/project/scripts/truck_parts.gd` | what both builders return |
| `hosts/godot/project/scripts/truck_standin.gd` | the present geometry in code |
| `hosts/godot/project/scripts/truck_model.gd` | loads and checks `truck.glb` and `rig.json` |
| `hosts/godot/project/scripts/rig.gd` | where each moving part is for given hubs; pure mathematics |
| `hosts/godot/src/dt_crumbs.*` | lumps that fall off the truck |
| `hosts/godot/project/shaders/` | new `truck_part.gdshader`, `dirt_part.gdshader`, `truck_shade.gdshaderinc` |
| `tools/truck/` | `inspect.py`, `build.py`, `check.py`, `parts.json`, `make_truck.sh` |
| `tools/compare_upscalers.sh` | the measurements of Task 3 |
| `assets/vehicles/race_truck/` | `truck.glb`, `rig.json`, `source.json`, `LICENSE.txt` |

---

## Part A – room in the budget (needs no model)

### Task 1: Honest motion for temporal upscaling

**Files:** Modify `hosts/godot/src/dt_clods.*`, `hosts/godot/src/dt_rubble.*`, `hosts/godot/src/dt_terrain.*`, `shaders/roadside.gdshader`, `shaders/spray_mud.gdshader`, `scripts/roadside.gd`, `scripts/spray.gd`, `tests/test_flight.gd`. Create `scripts/picture.gd` (only the function below), `tests/test_motion.gd`.

**Interfaces – Produces:** `static func pixel_angle(fov_deg: float, height: int, scale: float) -> float` in `picture.gd`; `DtClods.get_drawn() -> int`; `DtTerrain.get_teleported() -> int` (tiles in the last selection); shader uniform `pixel` in both shaders, set by `set_pixel(angle: float)` on roadside and spray.

Decisions:

- A clod keeps one place in the MultiMesh from its first picture to its last; the bits of its radius remain its name. In its first picture it has size zero at its own position, so its motion starts there. Empty places have size zero. The visible count is the highest used place plus one.
- A lump of `DtRubble` that replaces an old one starts at size zero in the same way (`dt_rubble.cpp` reuses places in a ring).
- `DtTerrain::draw` calls `instance_teleport` after `instance_set_transform` whenever the instance is new, was hidden or held another tile.
- Blades and stakes use `pixel` instead of 0.0008. Drops use `0.9 * pixel` instead of 0.0006. Until Task 2 sets it, `pixel` is 0.000655.

- [ ] Failing tests: `clod_keeps_its_place` (240 pictures of full throttle in mud, no clod seen in two pictures changes its place), `new_clod_starts_at_size_zero_where_it_is` (within 0.01 m), `every_new_tile_is_teleported` (first selection: all drawn tiles; same viewer again: 0), `pixel_angle_values` (62°, 1834 lines: 0.000655, 0.000978 and 0.001310 rad at scale 1, 0.67 and 0.5, each ± 0.000001).
- [ ] Skip places of size zero in `test_flight.gd`; its limits stay.
- [ ] Commit `Give clods and tiles true motion between pictures`.

### Task 2: Choosing and measuring the picture

**Files:** Modify `scripts/picture.gd`, `scripts/main.gd`, `scripts/measure.gd`, `scripts/shot.gd`. Create `scripts/sheet.gd`, `tests/test_picture.gd`, `tools/compare_upscalers.sh`.

**Interfaces – Consumes:** Task 1. **Produces:**
`static func apply(viewport: Viewport, options: Dictionary) -> String` (what was asked for, or an error); `static func complaint() -> String` (empty, or what the engine said when it chose something else).
Options: `--upscale=off|mfx_temporal|mfx_spatial|fsr2`, `--scale=<0.33..1>`, `--aa=none|smaa`, `--vsync=on|off`, `--csv=<file>`, `--record=<file>`.

Decisions:

- The engine has no getter for the mode really in use and only prints a warning once. A `Logger` added with `OS.add_logger` keeps messages that contain `scaling`, behind a `Mutex`, because the engine calls it from any thread. In runs with `--measure` or `--shot` such a message ends the run with code 1.
- The scale never changes while driving. The size of a pixel is set in every picture, because the field of view changes with speed.
- The CSV has one row per picture: simulation time, time between pictures, CPU, GPU. The report adds the share of missed refreshes (longer than 1.5 refreshes) and the simulation times of the ten slowest GPU pictures.
- `compare_upscalers.sh <folder>` records the built-in drives `bogged` and `mud_fast` with `dt_run --record`, runs the modes in turn, and builds the sheets with `sheet.gd`.

- [ ] Failing tests: `unknown_mode_is_refused_and_named`, `scale_outside_limits_is_refused`, `options_reach_the_viewport`, `engine_warning_becomes_complaint` (a warning with the engine's wording is pushed by the test), `csv_has_one_row_per_picture`, `ten_slowest_are_the_slowest`.
- [ ] With a window: `--upscale=mfx_temporal --scale=0.2` is refused; at 0.67 there is no complaint.
- [ ] Commit `Add upscaler options and per-picture measurements`.

### Task 3: Upscaler comparison (Task 11 of the first plan)

**Files:** Modify `project.godot`, `scripts/picture.gd` (default), `shaders/ground.gdshaderinc` (only if textures are too soft), the spec (sections 6 and 15).

| Run | Method | Scale | Why |
|---|---|---|---|
| 0 | none | 1.0 | today |
| 1 | MetalFX temporal | 0.67 | candidate |
| 2 | FSR 2 | 0.67 | gets a mask of transparent mud, which Godot does not pass to MetalFX |
| 3 | MetalFX temporal | 0.5 | reserve for the forest |
| 4 | MetalFX spatial + SMAA | 0.77 | no history, so no trails |

- [ ] `bogged` three times in alternating order and `mud_fast` once per mode, warm machine, `--vsync=off`: 20 runs of about a minute. The winner once more with `GODOT_MTL_SYNC_MODE=none`.
- [ ] The cost of an upscaler is the difference of whole pictures, because MetalFX temporal has no entry of its own in the GPU profile.
- [ ] One sheet per place, all modes side by side: lugs at speed, flying mud against the sky, grass at 20–60 m, edge of the truck, ruts at 60 m, standing wet mud.
- [ ] Rule: the cheapest mode without visible trails behind flying mud. FSR 2 wins over MetalFX if only MetalFX smears and FSR 2 costs at most 1 ms more. **The user decides on the sheets and by driving the two best.**
- [ ] If ground textures are softer than in run 0, multiply `dx` and `dy` in `ground_surface` by the scale.
- [ ] Pass: GPU 99th percentile ≤ 10 ms in `bogged`. Above 11 ms the pixels are not the limit: find the part with `--gpu-profile` and fix it before Part B adds cost.
- [ ] Write mode, scale and numbers into the spec, commit `Choose the upscaler for the test area`.

## Part B – the truck

### Task 4: Separate building from placing

**Files:** Modify `scripts/truck.gd`, `scripts/dirt.gd`. Create `scripts/truck_parts.gd`, `scripts/truck_standin.gd`, `scripts/rig.gd`, `tests/test_truck.gd`, `tests/standin_parts.json`. Needs no model.

**Interfaces – Produces:**

```gdscript
# truck_parts.gd, extends RefCounted; scripts load each other with preload as today, without class_name
var body: Node3D                 # origin in the centre of mass
var wheels: Array[Node3D]        # front left, front right, rear left, rear right
var movers: Array[Rig.Mover]
var blurred: Array[Array]        # per wheel, parts replaced by the blur
var smeared: Array[Array]        # per wheel, the blur itself
var wheel: Dictionary            # radius, width, lugs, spokes, groove, rings
var mud: Mesh                    # null: no mud with volume

# rig.gd
class Mover: var node: Node3D; var kind: StringName; var end: Vector3; var to: StringName; var at: Vector3
static func place(movers: Array[Mover], hubs: Array[Transform3D]) -> void
```

`hubs` are in truck axes: origin of `body⁻¹ * wheel`, turned only by `steer_angle` (+ = right). `TruckStandin.build(vehicle: Dictionary) -> TruckParts`. `Truck.build(source: DtHost, vehicle: Dictionary, folder := "")`. `truck_parts.gd` also makes the two blur meshes of a wheel from the numbers in `wheel`, for both builders. The truck adds them after `dirt.cover`, which makes their noise and would otherwise put its film on them. `truck.gd` keeps `_sharp`, `_smeared`, `turned`, `BLUR_FROM`, `BLUR_FULL` and `_add_rubble`, which `test_flight.gd` uses.

Kinds, all relative to the part's place at rest. `to` names a hub (`hub_fl`, `hub_fr`, `hub_rl`, `hub_rr`) or an earlier mover, `at` is the joint there at rest:

| Kind | Moves |
|---|---|
| `hub` | with a hub, steering included, no spin |
| `upright` | up and down with a hub; turns by its steering about the line from `at` to `end`, the lower and upper ball joint, so that the arms do not swing. The wheel stays where the core has it: at full lock the upright is up to 16 cm off its centre, behind the brake disc |
| `axle` | to the middle of the rear hubs, rolled by their difference in height |
| `arm` | turns about its origin so that `end` meets the joint, length scaled to fit |
| `slide` | the same without scaling; tube and rod of a damper, each from its own end |
| `spring` | the same, scaled along its length only |

- [ ] Before the change, write name, triangle count, bounds and place of every part of the stand-in at three moments of a drive without steering to `tests/standin_parts.json`.
- [ ] Failing tests: `standin_is_unchanged` (that file, 0.1 mm; a link may be turned about its own length), `joints_meet` (every `arm` and `spring` within 1 mm; compression 0, 0.13 and 0.35 m, steering -32, 0 and 32°, left and right different), `axle_rolls_between_hubs`, `nothing_moves_at_rest`. `test_flight.gd` and `test_dirt.gd` pass without new limits.
- [ ] Commit `Separate the parts of the truck from their motion`.

### Task 5: Load a truck from files

**Files:** Create `scripts/truck_model.gd`, `shaders/truck_part.gdshader`, `tests/truck_fixture.gd`, `tests/test_model.gd`. Modify `scripts/truck.gd`, `scripts/main.gd` (folder and option), `shaders/paint.gdshader`. Needs no model: the fixture writes the stand-in itself as `truck.glb` and `rig.json`.

**Interfaces – Consumes:** Task 4. **Produces:** `TruckModel.load(folder: String, vehicle: Dictionary) -> TruckParts`, null on failure with `TruckModel.reason: String`; `--truck=model|standin|<folder>`, default `model` from `assets/vehicles/race_truck` beside `data`. The format:

```json
{ "version": 1, "vehicle": "race_truck", "glb_sha256": "...",
  "wheel": { "radius": 0.46, "width": 0.32, "lugs": 36, "spokes": 15, "groove": 0.02, "rings": [0.07] },
  "movers": [
    { "part": "upright_fl", "kind": "upright", "end": [-0.71, 0.09, -1.5], "to": "hub_fl", "at": [-0.71, -0.28, -1.55] },
    { "part": "arm_low_fl", "kind": "arm", "end": [-0.71, -0.28, -1.55], "to": "upright_fl", "at": [-0.71, -0.28, -1.55] },
    { "part": "spring_fl", "kind": "spring", "end": [-0.5, -0.1, -1.5], "to": "arm_low_fl", "at": [-0.5, -0.1, -1.5] } ],
  "materials": { "paint": { "color": [0.86, 0.30, 0.04], "roughness": 0.42, "metallic": 0, "clearcoat": 1 } },
  "livery": { "line": [0.2, 0.22], "number": [0.17, 0.06], "roof": 0.9, "gaps": false } }
```

The numbers are examples. Every node in the GLB has its origin in its joint and its place at rest in truck axes, so joints are stored once. Required nodes: `body` with all fixed parts below it, `wheel_fl`, `wheel_fr`, `wheel_rl`, `wheel_rr` and every `part` of `movers`. Below a wheel, meshes whose names begin with `lugs`, `spokes` or `bolts` give way to the blur. `mud` is optional. Vertex colour red is baked ambient occlusion, absent = 1. Names never end in `wheel`, `col`, `rigid`, `vehicle` or `occ`, which Godot's importer gives a meaning.

Materials are built from the names `paint, dark, metal, rubber, plastic, interior, spring, glass, lamp_white, lamp_red`. `paint` keeps the projected livery and reads its measures from `livery`; the stand-in passes today's values. An unknown name becomes `dark` with one line of warning. The files are read at run time with `GLTFDocument`, without Godot's import step.

- [ ] Failing tests: `standin_survives_the_round_trip` (parts, triangles and places as before, 1 mm), `falls_back` with a named reason for: missing folder, GLB cut in half, wrong SHA-256, version 2, missing required part, mover naming an unknown part, `NaN` in a joint; `wheel_numbers_reach_the_blur` (a fixture with 36 lugs), `loads_within_1.5_s`.
- [ ] Commit `Load the truck from a model file`.

### Task 6: Build the model

**Files:** Create `tools/truck/*`, `assets/vehicles/race_truck/*`. Modify `THIRD_PARTY.md`, `.gitignore`. Touches nothing of the shell.

**Interfaces – Consumes:** the format of Task 5. **Produces:** `tools/truck/make_truck.sh <archive>`: checks the SHA-256, runs `blender --background --factory-startup --python-exit-code 1 --python <step>`, writes the asset folder. `parts.json` maps mesh number, optionally with a side, to part and material.

- [ ] `inspect.py` writes numbered contact sheets and a table of the 301 meshes. Complete `parts.json` with them; every mesh is assigned or listed under `dropped` with a reason.
- [ ] `build.py`, in this order:
  1. Weld vertices, drop duplicates, smooth by 35°. Map (x, y, z) to (-z, y, x), scale by 0.0067915, move the axles to z = -1.534 and +1.416 and the hubs to y = -0.19.
  2. Scale each wheel to 0.92 x 0.32 m, move hubs, uprights and brakes to x = ± 0.99. Split the spokes from the rim, merge bolts into the rim, count lugs and spokes, measure the groove.
  3. Split meshes that hold both sides or tube and rod. Set origins to the joints: the centres of bushes and ball ends. Where a joint is missing, add a plain tube with the same name. Stub axle, brake disc and caliper are of kind `hub`, the upright is of kind `upright`.
  4. Push the edges of the arches outwards along the radius until every tyre has 2 cm of air over the whole travel and steering.
  5. **Close the gap below the belly:** a skid plate from the front bar to the gearbox and a slider tube under each door, lowest edge 0.41 m above the ground at rest, clear of the trailing arms.
  6. Trim tubes that stand in the view of the bonnet camera at (0, 0.8, -0.75).
- [ ] `check.py` fails the build unless: all parts of `rig.json` exist; nose at -Z; tyre 0.92 x 0.32 m ± 2 mm; hubs within 2 mm; no tyre triangle inside the body at compression 0, 0.13, 0.25 and 0.35 m with -32, 0 and 32°; damper rod and tube overlap by at least 4 cm at full droop; length changed by at most 8 % for rear links, 14 % for front arms, 16 % for drive shafts and 22 % for tie rods; lowest fixed point 0.40–0.43 m above the ground; at least 85 % of the bonnet camera's upper half of view free; at most 150 000 triangles without `mud`, 14 000 per wheel, 90 mesh surfaces and 15 MB.
- [ ] `test_model.gd` also runs on the real folder: `joints_meet` with the limits of Task 4.
- [ ] List every change in `THIRD_PARTY.md` and `LICENSE.txt`; `source.json` holds address, licence, date and SHA-256. The archive itself stays out of git until the user agrees.
- [ ] Pictures side, front, rear, wheel, once at rest and once landing from a jump. **The user drives the clean truck and judges its shape.** Commit `Add the race truck model`.

If the user rejects the body, the backup of spec section 14 applies: the same chassis and rig with our own panels. Only `parts.json` and one step of `build.py` change.

### Task 7: Mud with volume that falls off

**Files:** Modify `scripts/dirt.gd`, `src/dt_dirt.*`, `src/register_types.cpp`, `shaders/dirt_shell.gdshader`, `shaders/dirt_tread.gdshader`, `shaders/dirt_wheel.gdshader`, `tests/test_dirt.gd`. Create `shaders/dirt_part.gdshader`, `src/dt_crumbs.*`. Developed on the stand-in, needs no model.

**Interfaces – Consumes:** `TruckParts.mud`, `TruckParts.wheel`. **Produces:** `void DtDirt::shake(int wheel, float strength)`; `std::vector<Fallen> DtDirt::take_fallen()` with `struct Fallen { Vector3 at; float size; }`; `DtCrumbs : MultiMeshInstance3D { void update(DtHost*, const Ref<DtDirt>&); int get_count() const; }`.

Decisions:

- `make_shell` stops at 400 000 triangles and drops the rest, so it stays only for the stand-in. A model brings its own `mud` mesh whose vertex colour red is the greatest thickness as a share of 8 cm. A model without one gets the film only.
- All fixed parts of a model enter the dirt box as thin: they stop flying mud and get the film.
- Thick wet mud sags: the shell moves from its normal towards the ground by `0.6 * wetness * smoothstep(0.5, 1, amount)`, with the direction of the ground passed in truck axes, so that lumps hang from lips and sills.
- Arms, axle, uprights and dampers take the dirt of their wheel in their own coordinates, 70 % on the lower half and 35 % above. Today they are dirty only while they pass through dirty cells of the body.
- Tyres get a second band on the sidewall and the inner rim, driven by `coat` and `depth`. Lugs, rings and groove come from `TruckParts.wheel`.
- Mud leaves in lumps: when a wheel enters the last 6 cm of its travel, where the bump stop begins, cells within 0.7 m of it with mud above 0.6 lose a quarter; cells that slide off by their weight do the same. At most 8 lumps per picture and 200 in the air. They keep their place in the MultiMesh as in Task 1, fall, lie for 3 s and shrink. They are only picture and never enter the mass balance.

- [ ] Failing tests: `clean_truck_drops_nothing`, `shaking_a_muddy_truck_drops_lumps` (at least 10, mean thickness falls), `lumps_start_outside_the_body`, `lumps_are_gone_after_5_s`, `arms_are_dirty_after_the_mud` (their dirt equals that of their wheel, also at the end of the travel), `model_without_mud_mesh_has_film_only`, `mud_mesh_is_not_cut` (a mesh of 40 000 triangles arrives whole), `wheel_numbers_reach_the_dirt` (rings and groove).
- [ ] Pictures: bogged, after 100 km/h through mud, wheel close-up, the same after 60 s of dry road.
- [ ] Cost: GPU median in `bogged` grows by at most 0.2 ms with the stand-in.
- [ ] Commit `Let mud hang from the truck and fall off`.

### Task 8: Finish the truck

**Files:** Modify `tools/truck/build.py`, `check.py`, `assets/vehicles/race_truck/*`, `THIRD_PARTY.md`, `shaders/paint.gdshader`, `scripts/truck_model.gd`, `tests/test_model.gd`.

- [ ] Front without a brand: own grille of a plain mesh with a light bar, own lamps in the openings, the mark and both lamp shells removed. Tail lamps, tinted windscreen, open side windows with nets, cabin floor and firewall so that no ground shows through.
- [ ] Livery stays orange, dark blue and cream with number 27; plates on doors, roof and bonnet, two invented word marks. The shader has only the door plate today; roof and bonnet plate join it with measures in `livery`, the word marks are thin meshes from `build.py`.
- [ ] Bake ambient occlusion into vertex colours, body, wheels and suspension separately, after splitting body edges longer than 8 cm. No texture coordinates are needed for it, for the livery or for the dirt.
- [ ] `mud` mesh for arches, sills, lower doors, skid plate, bumper undersides and tail: edges ≤ 4 cm, 8 cm thick in arches, 5 cm on sills, 2 cm on doors, fading to zero over the last 6 cm of every zone.
- [ ] New checks: mud mesh ≤ 40 000 triangles and nowhere farther than 1 cm from the body; its open edges have thickness 0; ambient occlusion in the arches below 0.5 and on the roof above 0.9; every ray from the eyes of the driver downwards hits the truck.
- [ ] Pictures beside those of Task 6. **The user approves front and livery.** Commit `Finish front, livery and mud of the race truck`.

## Part C – light and wet mud

### Task 9: Light under the truck and wet mud close up

**Files:** Modify `shaders/ground.gdshaderinc`, `shaders/ground_tile.gdshader`, `shaders/soil.gdshaderinc`, `scenes/main.tscn`, `scripts/main.gd` (one line in `show_frame`). Create `shaders/truck_shade.gdshaderinc`, `tests/test_light.gd`. Works with the stand-in.

Decisions, all inside the existing shaders and without new passes:

- **Truck on the ground:** sky light under the truck fades to 25 %, computed from the place of the ground below a box of 2.0 x 4.2 m; full strength up to 0.3 m below its underside, gone at 1.5 m.
- **Truck in the water:** where the reflected ray meets that box, `RADIANCE` takes the colour of the truck instead of the sky, only where roughness is below 0.3 and within 15 m.
- **Water in the relief:** in wet mud nearer than 10 m the lowest third of the small shapes fills with a film: slope x 0.3, roughness 0.10, edge 5 mm wide. A second, finer relief appears from 8 m to 4 m. Both skip their texture reads beyond that distance.
- **Shadows stay as they are.** The defaults of the engine end the splits at 9, 18 and 45 m of the 90 m, and the first one just holds the whole truck in the chase view (camera 5.9 m behind). Its texel is 1.1 cm at 62° and 1.4 cm at 78°. A first split at 12 m would make it a third coarser. If the pictures show steps in the shadow of the truck, try a shadow map of 8192 and keep it only within the cost below.
- Exposure and colours change only by comparing pictures. The sun does not move.

- [ ] Failing tests: `shade_values` (the function repeated in the test, whose source text is compared as `test_dirt.gd` does for puddles: middle of the truck ≤ 0.3, 1 m beside it ≥ 0.9, truck 2 m in the air = 1), `ground_gets_the_place_of_the_truck` (uniform equals the pose in every picture), `far_ground_is_unchanged`.
- [ ] Pictures before and after from the same recordings: wheel in wet mud, truck beside a puddle, chase view against the sun, bonnet view.
- [ ] Cost: GPU median in `bogged` grows by at most 0.5 ms.
- [ ] Commit `Ground the truck in light and wet mud`.

### Task 10: Prove it and hand over

**Files:** Modify the spec (sections 13–15), `THIRD_PARTY.md`, `hosts/unreal/README.md` (reads `rig.json`, order of the movers).

- [ ] `bogged` and `mud_fast` with `--truck=standin` and `--truck=model`: median GPU time differs by at most 0.3 ms, 99th percentile ≤ 11 ms. Together with 0.2 ms of Task 7 and 0.5 ms of Task 9 this is the 1 ms between the limit of Task 3 and that of the step. If not, cut in this order: film on parts inside the cabin, shadows of small parts, triangles of the rims.
- [ ] One 15-minute run on mains power at a fixed 60 Hz: the user drives, `--measure=900 --record=<file>`. All limits of Global Constraints. Watch for frozen pictures, a known open Metal problem of Godot 4.8. The forest plan repeats this run.
- [ ] Correct the spec: the dirt needs no unwrapped texture; wheelbase and body fit without shortening; upscaler and numbers.
- [ ] Every point of spec section 10 has a picture. **The user drives and decides about the next step.** Commit `Record the measurements of the truck and its look`.

## Order

| Can run at the same time | Because |
|---|---|
| 1, 4 | `dt_clods`, `dt_rubble`, `dt_terrain`, roadside and spray against `truck.gd`, `dirt.gd` |
| 2, 4 | after 1; `main.gd` belongs to 2 |
| 3, 5 | after 2 and 4; 3 needs the screen and an otherwise idle machine while it measures |
| 6, 7, 9 | `tools/truck` and assets; dirt; ground shaders and scene. 6 can start at once with `inspect.py` and `build.py`, only its last test needs 5; 7 needs 4; 9 needs 3, which may touch the same shader and sets the mode in which its cost is measured |
| 8 | after 5, 6 and 7 |
| 10 | last |

The user gets something to drive after 3 (smoother picture), 6 (the real truck), 7 (heavy mud), 8 and 9. Tasks 1–5, 7 and 9 do not depend on the model file.

Shared with `2026-12-29-muddy-forest.md`: `dt_terrain.*` (Task 1), `main.gd` (Tasks 2, 5, 9), `dt_dirt.*` (Task 7), the ground shaders and `main.tscn` (Task 9). Merge these tasks before the forest changes the same files. The forest's sun map later multiplies the same `RADIANCE` and sky light, so `truck_shade.gdshaderinc` returns factors and writes no built-in itself; its two shadow splits replace the defaults of the engine, which Task 9 keeps.

## Needs the user

**Downloads: none are open.**

| What | Source | Size | State |
|---|---|---|---|
| Truck model, glTF | the Sketchfab page linked in spec section 14 | 2.7 MB | downloaded |
| Blender 5.3 | blender.org | – | installed, 5.3.1 |
| Truck model, original FBX | the same page, needs a login | 6.2 MB | only if the glTF turns out to lack surfaces; its conversion has 4 721 triangles fewer |

**Decisions:**

1. After Task 3: the upscaler, from the sheets and by driving the two best.
2. After Task 6: the shape of the truck with skid plate and raised arches.
3. Before the archive is committed: may the untouched original (2.7 MB) lie in the public repository beside the changed model? The licence allows it with credit and non-commercially, and anyone could then repeat the build. Without a yes only its address and SHA-256 are published.
4. After Task 8: front and livery.

**Time at the machine:** about 25 minutes without other use for Task 3 and 15 minutes of driving for Task 10, both on mains power with the display fixed at 60 Hz for the last one.

## Verified and estimated

Verified in the files of this repository, the model and the sources of Godot 4.8: all measures of the model, the mapping of its axes, travel from rest, the clearance, the limit of `make_shell`, clods changing places, tiles without teleport, the silent change of the upscaler, the passes that screen effects add, `RADIANCE` in shaders.

Estimates to be replaced by measurements: every cost in milliseconds, the 10 ms after Task 3, the budgets for triangles and surfaces, 15 spokes, the depth of the groove, the change in length of the front links (computed from the ends of the meshes, not from exact joints), the quality of the baked occlusion. Which small piece belongs to which part is read from sizes and pictures until the contact sheet confirms it.
