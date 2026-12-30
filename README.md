<p align="center">
  <img src="docs/images/hero.jpg" alt="Dust Trucks: an orange race truck ploughing through deep mud at 84 km/h" width="100%">
</p>

<h3 align="center">Off-road racing where the ground is part of the simulation.</h3>

<p align="center">
  <img alt="Platform: macOS on Apple silicon" src="https://img.shields.io/badge/macOS-Apple%20silicon-1a1611">
  <img alt="Engine: Godot 4.8" src="https://img.shields.io/badge/Godot-4.8-478cbf">
  <img alt="Core: C++20" src="https://img.shields.io/badge/core-C%2B%2B20-f2a33a">
  <a href="LICENSE"><img alt="Code licence: MIT" src="https://img.shields.io/badge/code-MIT-4c9a5b"></a>
  <a href="THIRD_PARTY.md"><img alt="Truck model: CC BY-NC 4.0" src="https://img.shields.io/badge/truck%20model-CC%20BY--NC%204.0-b5533c"></a>
</p>

<p align="center">
  <a href="#play-it">Play it</a> ·
  <a href="#controls">Controls</a> ·
  <a href="#under-the-hood">Under the hood</a> ·
  <a href="#where-it-stands">Where it stands</a> ·
  <a href="#licence">Licence</a>
</p>

Mud here is not a texture with less grip. Wheels sink into it, push it aside, throw it into the air and leave ruts that
are still there on your next lap. Hit the mud field at 90 km/h and the truck floats across. Crawl in at 10 and it digs
itself in until you rock it free.

**Keeping your momentum is the whole game.**

<table>
  <tr>
    <td width="50%"><img src="docs/images/chase.jpg" alt="The view while driving, mud flying from all four wheels"><br><sub>Flat out through wet mud</sub></td>
    <td width="50%"><img src="docs/images/ruts.jpg" alt="A spinning rear wheel deep in the rut it has dug"><br><sub>Every rut is real geometry, dug by the wheel</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/images/bogged.jpg" alt="The truck stuck in mud with its wheels spinning"><br><sub>Too slow, too much throttle: stuck</sub></td>
    <td width="50%"><img src="docs/images/sand.jpg" alt="The truck on rippled sand with a cloud of dust behind it"><br><sub>Sand carries you at speed and swallows you when you stop</sub></td>
  </tr>
</table>

<sub>All pictures are drawn by the game itself; only the title at the top was added.</sub>

## What makes it different

- **Ground that moves.** Wet mud slowly flows back into the ruts, firm mud keeps its walls, sand slides down. Soil is
  moved, never lost.
- **A truck that works for its grip.** 290 kW, four driven wheels, long-travel suspension, low range and locking
  differentials. Clogged tread slips until wheel speed cleans it, and the belly can hang up on the mud.
- **Dirt that builds up.** Mud lands where the wheels throw it, and dries lighter than it landed.
- **Sound made on the fly.** The V12, the wind and the stones under the floor are synthesised from what the truck is
  doing. There are no recorded samples.
- **Tune it while you drive.** Press <kbd>Tab</kbd> for sliders that change the physics live.

## Play it

There is no download yet, so you build it yourself. You need a Mac with Apple silicon, Apple's Command Line Tools and
[Homebrew](https://brew.sh). Development happens on an M4 Pro; other machines are untested.

```bash
xcode-select --install          # skip if you already have the tools
brew install scons
brew install --cask godot       # version 4.8 is required

git clone https://github.com/yardee/dust-trucks.git
cd dust-trucks
tools/fetch_godot_cpp.sh
tools/play.sh
```

The first start compiles everything and takes longer. For a smaller window use `tools/play.sh --size=1600x900`.

## Controls

A gamepad takes over as soon as you touch it. The in-game text is in Czech for now.

| | Keyboard | DualSense |
|---|---|---|
| Throttle, brake | <kbd>W</kbd> <kbd>S</kbd> or arrows | R2, L2 |
| Steer | <kbd>A</kbd> <kbd>D</kbd> or arrows | Left stick |
| Reverse | Hold <kbd>S</kbd> once stopped | Hold L1 |
| Handbrake | <kbd>Space</kbd> | R1 or cross |
| Low range | <kbd>Q</kbd> | Square |
| Lock differentials | <kbd>E</kbd> | Circle |
| Change camera | <kbd>C</kbd> | Triangle |
| Look around | | Right stick |
| Back on the wheels | <kbd>R</kbd> | Create |

<kbd>Tab</kbd> tuning · <kbd>F1</kbd> help · <kbd>F2</kbd> graph · <kbd>F3</kbd> motion blur of the ground ·
<kbd>F11</kbd> full screen · <kbd>Esc</kbd> quit

> **Stuck?** Ease off. A little wheelspin pulls you out, a lot digs you in. Engage low range, lock the differentials
> and rock between forward and reverse.

## Under the hood

Everything that decides how the game feels lives in a C++ core that knows nothing about any engine. Godot reads the
input, draws the result and plays the sound.

```mermaid
flowchart TD
    data["data/<br>trucks, soils, worlds"] --> core
    core["core/<br>truck · soil · camera · sound"] --> api["one plain C interface"]
    api --> godot["Godot<br>the game"]
    api --> headless["Headless<br>tests and recorded drives"]
    api -.-> unreal["Unreal<br>planned"]
```

- The truck body is simulated 240 times a second, wheels and tyre contact 960 times.
- The ground is a grid of 5 cm cells, each with its own height, loose depth, moisture and density.
- Drives are recorded as input, so a replay runs the same simulation again and must end in the same state.

| Folder | What is inside |
|---|---|
| [`core/`](core) | the simulation and its tests |
| [`hosts/godot/`](hosts/godot) | the game: drawing, input, display |
| [`hosts/headless/`](hosts/headless) | `dt_run`, scripted drives without a picture |
| [`hosts/unreal/`](hosts/unreal/README.md) | notes for a future Unreal version |
| [`data/`](data) | trucks, materials, engines and worlds as JSON |
| [`docs/`](docs/superpowers/specs/2026-12-29-dust-trucks-design.md) | the design, in Czech |

<details>
<summary><b>Tests and scripted drives</b></summary>

```bash
tools/test.sh                   # the core
hosts/godot/test.sh             # the game, without opening a window

build/all/bin/dt_run --list     # built-in drives, after tools/test.sh
build/all/bin/dt_run mud_fast --record mud.rec
tools/play.sh --replay=mud.rec
```

A few tests measure speed and can fail on a busy computer. Run them again when it is idle.

</details>

## Where it stands

- [x] Test area: a gravel loop with crests, wet and firm mud, sand and rocks
- [x] Race truck with a full model, dirt and sound
- [ ] Muddy forest with fords
- [ ] Time trial against your own best lap
- [ ] Sand dunes, then a rocky canyon
- [ ] More trucks and computer opponents

## Licence

Code, data and documentation are under the [MIT licence](LICENSE).

**The truck model is not.** It is based on
[Trophy Truck Chassis W Body](https://sketchfab.com/3d-models/trophy-truck-chassis-w-body-924b4106827c42058262fd144a0c8e00)
by [✮𝖀𝖓𝖋𝖔𝖗𝖌𝖊𝖙𝖙𝖆𝖇𝖑𝖊 𝕹𝖆𝖒𝖊✮](https://sketchfab.com/austinchasejez23), was modified for this game and stays under
[CC BY-NC 4.0](https://creativecommons.org/licenses/by-nc/4.0/). The game with its assets, and the pictures on this page,
may therefore only be shared non-commercially. Details are in [THIRD_PARTY.md](THIRD_PARTY.md).
