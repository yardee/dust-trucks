# Unreal shell: the contract

There is no Unreal shell yet. This file says how to write one on top of `core/include/dt/dt_api.h`, so that it
drives exactly like the Godot shell. **Nothing here has been compiled or run in Unreal**, because neither Unreal nor
the full Xcode is installed. What was checked without them, and what was not, is listed at the end.

## Rules

- The shell reads input, draws state, plays samples and converts units. Physics, camera, input shaping, engine sound
  and race rules stay in the core. Do not use Chaos vehicles, a spring arm, camera shake, input smoothing or
  MetaSounds for any of that.
- The shell includes `dt/dt_api.h` and nothing else from the core.
- Code that both shells would need belongs in the core.
- The core never learns about an engine. `tools/check_core_is_engine_free.sh` checks this in every full `tools/test.sh`.

## Units and axes

| | Core | Unreal |
|---|---|---|
| Length | metre | centimetre |
| Forward, right, up | -Z, +X, +Y | +X, +Y, +Z |
| Handedness | right | left |
| Angles | radians | radians in `FQuat`, degrees in `FRotator` and `FieldOfView` |

```cpp
FVector  ToUnreal(const dt_vec3& V) { return FVector(-V.z, V.x, V.y) * 100.0; }   // positions and velocities
FQuat    ToUnreal(const dt_quat& Q) { return FQuat(Q.z, -Q.x, -Q.y, Q.w); }
FVector  ScaleToUnreal(const dt_vec3& S) { return FVector(S.z, S.x, S.y); }       // sizes along the part's own axes
```

A direction converts like a position without the factor 100. The rotation has its signs turned because the two
systems have different handedness: permuting its components like a position turns every part the wrong way.
Build rotations as `FQuat`, not `FRotator`, whose pitch has the opposite sign of a rotation about +Y.

Angles that are given on their own:

- `steer_angle`, + = right: `FQuat(FVector::ZAxisVector, steer_angle)`
- `spin_angle`, + = rolling forward: `FQuat(FVector::YAxisVector, spin_angle)`
- Wheel: `pose.rot` = body * steering * spin, already combined. A hub that only steers gets body * steering.

### Worked example

The truck is at (12.5, 0.8, -40) m, turned 30 degrees to the right and driving at 20 m/s. A lamp sits 1.475 m in
front of the body origin, 0.99 m to the right and 0.2 m below it.

| | Core | Unreal |
|---|---|---|
| Body position | (12.5, 0.8, -40) | (4000, 1250, 80) |
| Body rotation x, y, z, w | (0, -0.2588, 0, 0.9659) | (0, 0, 0.2588, 0.9659), yaw +30° |
| Velocity | (10, 0, -17.3205) m/s | (1732.05, 1000, 0) cm/s |
| Lamp on the body | (0.99, -0.2, -1.475) | (147.5, 99, -20) |
| Lamp in the world | (14.0949, 0.6, -40.7824) | (4078.24, 1409.49, 60) |

Converting the lamp's world position and composing it from the converted body pose must give the same point.
Without the turned signs the second way gives (4177.24, 1261.99, 60), 1.8 m away. Make this the shell's first test:

```python
import math
def pos(v): return (-v[2] * 100, v[0] * 100, v[1] * 100)
def rot(q): return (q[2], -q[0], -q[1], q[3])
def cross(a, b): return (a[1]*b[2] - a[2]*b[1], a[2]*b[0] - a[0]*b[2], a[0]*b[1] - a[1]*b[0])
def turn(q, v):
    t = [2 * c for c in cross(q[:3], v)]
    return [v[i] + q[3] * t[i] + cross(q[:3], t)[i] for i in range(3)]
def add(a, b): return [x + y for x, y in zip(a, b)]

body, lamp, half = (12.5, 0.8, -40.0), (0.99, -0.2, -1.475), math.radians(-30) / 2
q = (0.0, math.sin(half), 0.0, math.cos(half))
print(pos(add(body, turn(q, lamp))))
print(add(pos(body), turn(rot(q), pos(lamp))))   # both: 4078.24, 1409.49, 60.00
```

### Field of view

`camera_fov_deg` is **vertical**. `UCameraComponent::FieldOfView` is **horizontal**. Convert in every frame with the
real size of the viewport, because both the angle and the window change:

```
horizontal = 2 * atan(tan(vertical / 2) * width / height)
```

| Vertical | 3024 x 1964 | 16:9 |
|---|---|---|
| 62° (standing) | 85.55° | 93.78° |
| 78° (170 km/h) | 102.54° | 110.43° |

Used without conversion, 62 would show only 42.6° vertically on this display and feel much slower.

Set `bConstrainAspectRatio = false`, `bOverrideAspectRatioAxisConstraint = true` and
`AspectRatioAxisConstraint = AspectRatio_MaintainXFOV`. Otherwise the setting of the local player decides how the
angle is applied.
Check on screen: with the vertical angle at 62° a point 10 m ahead and 6.009 m above the camera axis lies on the
upper edge of the picture, for every window shape.

## Which call feeds what

Call everything except the audio from the game thread. One frame, in an actor or subsystem that ticks in
`TG_PrePhysics`, so that the camera of the same frame is used:

1. `dt_set_input`
2. `dt_get_frame`, `dt_get_clods`, `dt_get_spray` directly after each other. Each is interpolated to the moment of its
   call, so do not smooth or extrapolate again.
3. `dt_take_tiles` with the position of the camera.

| Call | Unreal feature | Notes |
|---|---|---|
| `dt_create`, `dt_destroy` | `UGameInstanceSubsystem` or an actor in the level | `data_dir` is an absolute path to `data/`. Show `dt_last_error` when NULL comes back. |
| `dt_start`, `dt_stop` | begin and end of play, pause | The core runs on its own thread at 240 Hz and does not follow Unreal's pause or time dilation. |
| `dt_set_input` | Enhanced Input, raw values | At least every 0.5 s while the core runs, or it releases all input. See below. |
| `dt_get_frame` body, wheels | movable mesh components without collision or physics | The body origin is the centre of mass. |
| `dt_get_frame` camera | `UCameraComponent` | Set the world transform directly. |
| `dt_get_frame` rumble | force feedback, large motors `rumble_low`, small motors `rumble_high`, both 0 to 1 | Whether Unreal drives the DualSense motors on macOS is open. |
| `dt_take_tiles` | height and surface textures, instanced grid | See Ground. |
| `dt_get_clods` | `UInstancedStaticMeshComponent` | See Clods. |
| `dt_get_spray` | one Niagara system with array inputs | At most 12 emitters. `amount` is kg/s, `size` the source radius in metres, `vel` the start velocity. `kind` selects mud, dust or water. |
| `dt_get_rocks` | static meshes | Once after `dt_create` and after `dt_replay`; make room for at least 48. For the 1 m engine sphere the scale is `2 * ScaleToUnreal(radii)`. A real rock mesh must fill the same ellipsoid, or wheels hit air. |
| `dt_render_audio` | procedural sound | See Audio. The only call outside the game thread. |
| `dt_ground_height` | nothing per frame | It can wait several milliseconds for a tick. |
| `dt_*_tunable*` | Slate or UMG panel built from the list | Group, limits and names come from the core. |
| `dt_record`, `dt_replay`, `dt_state_hash` | console commands | `dt_replay` works only while stopped, and can take a while if the recording was switched on late in a drive. |

**Input.** Keyboard: `digital = 1` and plain 0 or 1; the core turns taps into gentle throttle. S or Down is `brake`
only, the core reverses once the truck stands. Gamepad: `digital = 0`. Add no Enhanced Input modifiers that smooth or
curve the values. `look_x` + is right, `look_y` + is up. `next_camera`, `reset`, `low_range`, `diff_lock` and `reverse`
are the held state of the key, the core finds the edges. When the window loses focus, send an empty `dt_input`.

**Truck model.** Let Unreal import the shared glTF model. Its importer is expected to map glTF (x, y, z) to
(x, z, y) * 100, so a model that faces -Z in the file, like the core, arrives facing -Y. Put the mesh under the posed
component with a relative yaw of +90 degrees; import plus this yaw equals the conversion above exactly. Check it with
a test model whose nose, right side and roof have different colours.

### Ground

`dt_take_tiles` returns only new and changed tiles, nearest first. `height` and `surface` are valid until the next
call, and the render thread is behind the game thread, so **copy them before handing them to a render command**.

One tile: `s = 0.05 * 2^lod` metres, 33 x 33 samples, sample `[j * 33 + i]` at core x = `(tx * 32 + i) * s`,
z = `(tz * 32 + j) * s`. In Unreal i runs along +Y and j along **-X**:

```
X = -(tz * 32 + j) * s * 100    Y = (tx * 32 + i) * s * 100    Z = height * 100
normal = normalize((dh/dz, -dh/dx, 1))      dh/dx, dh/dz: core slopes, metres per metre
triangles (i,j) (i,j+1) (i+1,j)  and  (i+1,j) (i,j+1) (i+1,j+1)
```

This order is counter-clockwise seen from above, which should be Unreal's front face. If the ground is visible only
from below, swap two indices.

| Surface byte | 0 to 255 means |
|---|---|
| 0 material | `DT_MATERIAL_*`, an index, never filter it |
| 1 wetness | moisture 0 to 0.35; standing water is 255 |
| 2 compaction | density up to 15 % above the original, or hardly any loose layer |
| 3 rut | 0 to 20 cm below the untouched ground |

**Which tiles to draw.** Levels 0 to 3 reach R = 15, 30, 60 and 120 m from the position passed in. The core delivers a
tile 3 m before it is needed. Start with the level 3 tiles nearer than 120 m and draw every tile by quadrants: where
the child tile (`2 * tx + a`, `2 * tz + b`, a and b 0 or 1) is nearer than the radius of its level, go down to the
child, otherwise draw this quarter of the parent. "Nearer" is the horizontal distance to the nearest point of the
tile. Hide the seams between levels with skirts, their samples differ at the common edge. Beyond 120 m draw a coarse
static mesh.

**How long to keep tiles.** Keep a received tile until it is farther than **1.5 * R + 3 m**. The core sends a tile
again only after it has forgotten it, and it looks for tiles beyond 1.5 * R only after every 3 m of movement. A shell
that drops them at exactly 1.5 * R gets permanent holes. A kept tile that lies outside its ring may be out of date, so
do not draw it. After `dt_replay` everything is sent again.

**Suggested drawing.** One 17 x 17 grid with a skirt as an instanced static mesh, one instance per quadrant, and two
atlas textures (`R32_FLOAT` height, `RGBA8` surface) with one 33 x 33 slot per kept tile. World position offset lifts the
vertices, per-instance data holds slot, quadrant and level. An update then writes two small texture regions and no
vertex buffers. Reserve 4096 slots (2112 x 2112 texels) and about 4500 instances. Enlarge the bounds of the component
by the height range, because culling does not know the offset. A `UProceduralMeshComponent` per tile is simpler for a
first picture, but means more than a thousand components.

Call it with `max = 64` per frame. At the start, after a reset to a distant place and after `dt_replay`, repeat it until
it returns fewer than `max`, before showing the picture: about 1400 tiles.

### Clods

Up to 6000 per frame. Each is a transform: `pos`, `rot`, and a uniform scale of `2 * radius` for the 1 m engine
sphere or a lump of the same size. Use opaque material, no collision and no shadows for the smallest. Keep the
instances and update them in one batch; `material` and `wetness` go into per-instance data.

Clods have no identity: when one lands, the last in the list takes its index. Motion vectors taken from an index are
therefore wrong now and then, and temporal upscaling may smear or flicker. Look for that first when comparing the
pictures. If it is visible in both engines, the core should add a velocity to `dt_clod` and raise `DT_API_VERSION`.

## Audio

`dt_render_audio` writes the finished mix as interleaved stereo floats from -1 to 1. Return a `ISoundGenerator` from
`USynthComponent::CreateSoundGenerator`. Epic marks generating directly in the component as due for deprecation.
Use two channels, `frames = NumSamples / 2`, the sample rate the generator was created with, and turn off
spatialization, attenuation, reverb and any limiter: the mix is already placed left and right.

**Thread rule.** Exactly one audio stream calls `dt_render_audio`, never two at the same time. It may overlap every
other call **except `dt_destroy`**. Stopping a sound in Unreal does not mean that the last callback is over, so
`Stop()` followed by `dt_destroy` can crash. Close this gate first. The generator holds it by shared pointer, because
the generator may live longer than the core:

```cpp
class FDtAudioGate {
 public:
  explicit FDtAudioGate(dt_sim* InSim) : Sim(InSim) {}

  // Audio thread. Never waits.
  void Render(float* Stereo, int Frames, int SampleRate) {
    Busy.store(true);
    if (Open.load()) dt_render_audio(Sim, Stereo, Frames, SampleRate);
    else std::fill_n(Stereo, 2 * Frames, 0.0f);
    Busy.store(false);
  }

  // Game thread, before dt_destroy. Waits at most for the block that is being made.
  void Close() {
    Open.store(false);
    while (Busy.load()) std::this_thread::yield();
  }

 private:
  dt_sim* Sim;
  std::atomic<bool> Open{true}, Busy{false};
};
```

Keep the default memory order; a weaker one breaks the gate. In the callback do not allocate, lock, log, touch a
`UObject` or call any other `dt_*` function. `dt_render_audio` itself neither locks nor waits for the simulation.
Order at the end of play: stop the sound, `Close()`, `dt_destroy`.

## Building

- Build the core with `scons`, not with UnrealBuildTool. Other compiler flags, above all contracted multiply-adds or
  fast maths, change the state hash. The result is `build/all/libdt_core.a`, arm64, for macOS 13 or newer.
- Link it into one module only. Exceptions stay inside the core.

```csharp
// DustTrucksCore.Build.cs
using System.IO;
using UnrealBuildTool;

public class DustTrucksCore : ModuleRules {
  public DustTrucksCore(ReadOnlyTargetRules Target) : base(Target) {
    Type = ModuleType.External;
    string Root = Path.GetFullPath(Path.Combine(ModuleDirectory, "<path to the repository root>"));
    PublicSystemIncludePaths.Add(Path.Combine(Root, "core", "include"));
    PublicAdditionalLibraries.Add(Path.Combine(Root, "build", "all", "libdt_core.a"));
  }
}
```

- The core reads `data/` with normal file functions. A packaged game must carry the folder as loose files, not inside
  a `.pak`.
- Build for arm64 only. A universal editor plugin would also need an Intel core, which is out of scope.
- This repository is public. Never commit engine source or engine content.

## What stays and what is redone

| Stays | Redone in Unreal |
|---|---|
| truck, mud, sand, rocks, clods, recordings | shaders for soil, dirt on the truck and spray |
| camera, field of view, input shaping | lighting, sky, reflections, shadows, post-processing |
| all sound | vegetation and distant landscape |
| race rules and times | menu, on-screen display, tuning panel |
| `data/*.json`, glTF models, PNG textures | materials built from them, engine import settings |

Expect work on light first: the ground changes shape all the time, so anything baked, including distance fields,
does not follow it.

## Installing, needs the owner of the Mac

Accounts, passwords and licences are for the owner to enter and accept. Everything below is free.

1. **Check versions before downloading.** On 29 December 2026
   [Epic's list](https://dev.epicgames.com/documentation/en-us/unreal-engine/macos-development-requirements-for-unreal-engine)
   gave for Unreal 5.8: macOS 14.5 or newer, Xcode 26.0 to 26.1.1, and Xcode 26.4 as not compatible. The project
   runs on macOS 27, which the list did not mention.
   [Users reported](https://forums.unrealengine.com/t/ue5-8-unable-to-build-game-on-macos-27/2746676) that packaging
   with 5.8.1 and 5.8.2 fails on macOS 27 with Xcode 27, and that a fix is on its way. Pick a version of
   Unreal that supports an Xcode which runs on the installed macOS. If there is none, wait.
2. Create an Epic Games account, install the Epic Games Launcher and install that Unreal version, for macOS only.
3. Install the matching **full Xcode** with an Apple account. The Command Line Tools are not enough. Start it once,
   accept the licence and let it install its components, including the Metal toolchain if it asks
   (`xcodebuild -downloadComponent MetalToolchain`).
4. Point Unreal to it, with `sudo xcode-select -s /Applications/Xcode.app` or `DEVELOPER_DIR`. `xcode-select` also
   changes the compiler that `scons` uses. After switching, rebuild the core and every shell before comparing hashes.
5. Create an empty C++ project from the editor, build and run it. Only then start on the shell.

## Order of work and proof

1. Link the core, compare `dt_api_version()` with `DT_API_VERSION`, print `dt_last_error` for a wrong `data_dir`.
2. The worked example above as an automation test.
3. **Same result:** play one recording with `dt_replay` and `dt_step` in the shell and in the headless host.
   `dt_state_hash` must be equal at the same tick. If not, look at the compiler flags first.
4. Truck as boxes and cylinders, camera, field of view, input. Then ground, clods, sound, spray.
5. Close and reopen play twenty times while the engine is loud, to test the end of the audio.
6. Compare both engines with the same recording, window size and display settings: picture, frame times, time needed for a
   change. The limits are CPU 12 ms and GPU 13 ms at the 99th percentile.

## What was checked

Checked without Unreal:

- Python: the worked example, 1000 random rotations and points, steering and spin signs, normals and winding, the
  glTF yaw under the assumed import mapping, and the field-of-view table.
- A small C++ host on the real core: the drawing rule never lacked a tile on 2400 frames at 170 km/h and 20 000 frames
  of wandering, if tiles are kept to 1.5 * R + 3 m. Dropped at 1.5 * R, the wandering left holes. It kept at most
  2202 tiles and drew about 4100 quadrants per frame.
- The audio gate as printed, against the real core with ThreadSanitizer and AddressSanitizer: no reports.

Not checked, take it as a plan: every Unreal class, setting and thread named here, the import mapping of glTF, the front
face, the Build.cs, the hash inside Unreal, and all statements about picture and speed. Confirm them against the
installed version.
