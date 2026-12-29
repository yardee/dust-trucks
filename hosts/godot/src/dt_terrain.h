#pragma once

#include <array>
#include <memory>
#include <vector>

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

#include "dt/dt_api.h"
#include "dt_host.h"

// Draws the ground from the height tiles of the core.
//
// Tiles stay where they are in the world; every one is an instance of one shared grid whose vertices read their
// height from a texture layer. Within 120 m the levels form a quadtree around the viewer that follows the delivery
// rule of the core. Skirts hide the steps between levels. Everything farther away is one coarse mesh fed by a map
// of the whole area, which is filled at the start and keeps the ruts made later.
class DtTerrain : public godot::Node3D {
  GDCLASS(DtTerrain, godot::Node3D)

 public:
  ~DtTerrain() override;

  // Reads the whole area once, so the simulation has to be open and stopped. The area is centred on the origin.
  void setup(DtHost *host, const godot::Vector2 &area_size);
  void update(DtHost *host, const godot::Vector3 &viewer);

  void set_tile_material(const godot::Ref<godot::ShaderMaterial> &material) { tile_material_ = material; }
  godot::Ref<godot::ShaderMaterial> get_tile_material() const { return tile_material_; }
  void set_far_material(const godot::Ref<godot::ShaderMaterial> &material) { far_material_ = material; }
  godot::Ref<godot::ShaderMaterial> get_far_material() const { return far_material_; }
  // For both materials. Later changes of tile_material itself have no effect, every level draws with a copy.
  void set_look(const godot::StringName &parameter, const godot::Variant &value);

  int get_drawn_tiles() const { return static_cast<int>(shown_.size()); }
  int get_received_tiles() const { return received_; }  // by the last update
  // By the last update: tiles that were not drawn before it, so that there is no motion to where they are.
  int get_teleported() const { return teleported_; }

 protected:
  static void _bind_methods();

 private:
  static constexpr int kLevels = 4, kSamples = 33, kCells = 32;
  static constexpr int kBorder = kSamples + 2;    // with the neighbours' samples, for the slopes at the edges
  static constexpr int kSide = 32;                // tiles; a level repeats after this many in x and z
  static constexpr int kMapCells = 16;            // cells of the far map per tile of the last level

  struct Slot {
    int tx = 0, tz = 0;
    int drawn_tx = 0, drawn_tz = 0;  // what the instance shows
    bool held = false, dirty = false, shown = false;
    uint32_t wanted = 0;
    float low = 0, high = 0;
    godot::RID instance;
    std::array<float, kBorder * kBorder> height;
  };
  struct Level {
    godot::RID heights, surfaces;
    godot::Ref<godot::ShaderMaterial> material;
    std::vector<Slot> slots;
  };
  struct Place {
    int lod, tx, tz;
  };

  Slot &slot(const Place &p) { return levels_[p.lod].slots[static_cast<size_t>(layer(p.tx, p.tz))]; }
  static int layer(int tx, int tz) { return (tx & (kSide - 1)) + (tz & (kSide - 1)) * kSide; }
  bool held(const Place &p);
  bool ready(const Place &p);
  void make_levels();
  void make_far(const godot::Vector2 &area_size);
  void receive(DtHost *host, const godot::Vector3 &viewer, bool everything);
  void store(const dt_tile &tile);
  void join(const Place &a, const Place &b, bool along_x);
  void store_far(const dt_tile &tile);
  void upload_slots();
  void upload_far();
  void select(const godot::Vector3 &viewer);
  void draw_tree(const Place &p, const godot::Vector3 &viewer);
  void draw(const Place &p);
  void clear();

  godot::Ref<godot::ShaderMaterial> tile_material_, far_material_;
  godot::Ref<godot::ArrayMesh> grid_, far_mesh_;
  std::array<Level, kLevels> levels_;
  std::vector<Place> dirty_, shown_, drawn_;
  std::vector<dt_tile> tiles_;
  uint32_t selection_ = 0;
  int received_ = 0, teleported_ = 0;
  godot::Vector3 viewer_, selected_from_;

  int map_x_ = 0, map_z_ = 0, map_width_ = 0, map_length_ = 0;  // first tile and size in tiles
  godot::PackedByteArray map_heights_, map_surfaces_;
  godot::RID far_heights_, far_surfaces_, far_instance_;
  bool map_changed_ = false;
  uint64_t map_uploaded_ = 0;  // ms
};
