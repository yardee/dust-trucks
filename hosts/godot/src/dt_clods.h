#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>

#include "dt/dt_api.h"
#include "dt_dirt.h"
#include "dt_host.h"

// Draws the flying lumps of soil. The multimesh needs colors, which hold the velocity in m/s relative to the truck, and
// custom data: material, wetness 0..1, a number 0..1 that differs between lumps and the radius in m.
//
// A lump keeps its place in the multimesh from its first picture to its last and has no size in the first one, so that
// the engine sees how it really moves. Empty places have no size either.
class DtClods : public godot::MultiMeshInstance3D {
  GDCLASS(DtClods, godot::MultiMeshInstance3D)

 public:
  void update(DtHost *host);
  int get_drawn() const { return drawn_; }  // by the last update, also those that have no size yet
  // The truck that lumps strike. The core lets them pass through it, so from there on they are not drawn.
  void set_dirt(const godot::Ref<DtDirt> &dirt) { dirt_ = dirt; }

 protected:
  static void _bind_methods();

 private:
  static constexpr double kNever = 1e30;
  struct Flight {
    godot::Vector3 position, velocity, axis;
    double struck = kNever;  // s, when it meets the truck
    int place = -1;
    bool known = false;  // from an earlier picture
  };
  int take_place();  // the lowest, which keeps empty ones from being drawn
  void leave_place(Flight &flight);
  void forget(int room);
  Flight &follow(const dt_clod &clod);  // moves its flight over from the picture before, or starts one

  std::vector<dt_clod> clods_;
  // The core gives neither velocities nor names. The radius stays the same from the start to the fall and seldom
  // repeats, so its bits tell which lump is which. Those that share it turn around different axes.
  std::unordered_multimap<uint32_t, Flight> flights_, before_;
  std::vector<Flight *> flying_;  // for each of clods_
  std::vector<int> free_;         // a heap
  int drawn_ = 0;
  double time_ = -1;
  godot::Ref<DtDirt> dirt_;
  godot::PackedFloat32Array buffer_;
};
