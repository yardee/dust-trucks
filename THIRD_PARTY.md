# Licences and credits

The source code, data files and documentation of Dust Trucks are under the [MIT licence](LICENSE).

**The MIT licence does not cover the third-party assets listed below.** Each keeps its own licence.
Because one of them is non-commercial, the game including its assets may only be used and shared
non-commercially. To use the project commercially, remove or replace that asset.

## Vehicle model – non-commercial

| | |
|---|---|
| Work | [Trophy Truck Chassis W Body](https://sketchfab.com/3d-models/trophy-truck-chassis-w-body-924b4106827c42058262fd144a0c8e00) |
| Author | [✮𝖀𝖓𝖋𝖔𝖗𝖌𝖊𝖙𝖙𝖆𝖇𝖑𝖊 𝕹𝖆𝖒𝖊✮](https://sketchfab.com/austinchasejez23) (Unforgettable Name, Sketchfab) |
| Licence | [Creative Commons Attribution-NonCommercial 4.0](https://creativecommons.org/licenses/by-nc/4.0/) |
| Folder | `assets/vehicles/race_truck/` |
| Changes | Turned, scaled to metres and fitted to the track and wheelbase of the simulation; vertices merged, normals computed anew, thin panels given a thickness, open surfaces closed; split into moving parts with origins in the joints, left half mirrored to the right; wheels scaled to 0.92 x 0.32 m, spokes and bolts separated; front uprights slimmed, brake housing and discs replaced by plain ones; dampers separated into tube and rod, springs refitted; rear axle moved by a few centimetres, anti-roll bar separated; fenders and bedsides drawn outwards by up to 18 cm over the wheels, wheel arches opened by up to 7 cm; belly pan, lower side panels, sliders and a strip behind the front fender added; cage tubes in front of the windscreen lowered, one removed; maker's mark and the bar with its outline removed from the grille; some small or hidden parts left out (`tools/truck/parts.json` names them); materials replaced by plain colours. `tools/truck/make_truck.sh` repeats all of it from the original archive, which is not in the repository. |
| Origin | `source.json` in the same folder: address, date and SHA-256 of the archive |

The modified model and the pictures of it in `docs/images/` stay under the same non-commercial terms. The author does not endorse this project.

## Tools fetched separately

- [godot-cpp](https://github.com/godotengine/godot-cpp), MIT, downloaded by `tools/fetch_godot_cpp.sh`
- [Godot Engine](https://godotengine.org), MIT, installed by the user
