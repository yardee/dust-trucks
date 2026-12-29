#include "dt_terrain.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/typed_array.hpp>

#include "convert.h"

using namespace godot;

namespace {

constexpr double kRadius[] = {15, 30, 60, 120};  // m, the rings of the core
constexpr double kFresh = 2;                     // m beyond its ring up to which a tile is drawn; the core sends 3 m
constexpr double kForget = 1.5;                  // times the radius of its ring, how long the core remembers a tile
constexpr int kLast = 3;
constexpr float kSkirt = 0.5f;                   // m
constexpr int kTilesPerFrame = 64;
constexpr double kJump = 10;                     // m the viewer cannot move between two pictures by driving
constexpr double kReselect = 0.4;                // m
constexpr uint64_t kMapInterval = 500;           // ms
constexpr int kFarTiles = 80, kFineFarTiles = 30, kFarQuads = 4;

constexpr double spacing_of(int lod) { return 0.05 * (1 << lod); }
constexpr double size_of(int lod) { return 32 * spacing_of(lod); }

double nearest(const Vector3 &viewer, int lod, int tx, int tz) {
  const double size = size_of(lod), x = tx * size, z = tz * size;
  const double dx = std::max({x - viewer.x, viewer.x - (x + size), 0.0});
  const double dz = std::max({z - viewer.z, viewer.z - (z + size), 0.0});
  return std::hypot(dx, dz);
}

double ground_distance(const Vector3 &a, const Vector3 &b) { return std::hypot(a.x - b.x, a.z - b.z); }

Ref<Image> image_of(int width, int height, bool mipmaps, Image::Format format, const PackedByteArray &data) {
  Ref<Image> image = Image::create_from_data(width, height, false, format, data);
  if (mipmaps) image->generate_mipmaps();
  return image;
}

// A square of quads with a skirt. UV holds the sample, UV2.x is 1 on the lower edge of the skirt.
struct GridBuilder {
  PackedVector3Array vertices;
  PackedVector2Array samples, skirts;
  PackedInt32Array indices;

  int add(const Vector2 &sample, const Vector2 &extra) {
    vertices.push_back(Vector3(sample.x, 0, sample.y));
    samples.push_back(sample);
    skirts.push_back(extra);
    return static_cast<int>(vertices.size()) - 1;
  }

  void quad(int a, int b, int c, int d) {
    for (const int i : {a, b, c, a, c, d}) indices.push_back(i);
  }

  Ref<ArrayMesh> mesh() const {
    Array arrays;
    arrays.resize(Mesh::ARRAY_MAX);
    arrays[Mesh::ARRAY_VERTEX] = vertices;
    arrays[Mesh::ARRAY_TEX_UV] = samples;
    arrays[Mesh::ARRAY_TEX_UV2] = skirts;
    arrays[Mesh::ARRAY_INDEX] = indices;
    Ref<ArrayMesh> out;
    out.instantiate();
    out->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
    return out;
  }
};

// Adds quads x quads squares and a skirt around them. `extra` makes the second coordinate of a vertex from whether
// it lies on the lower edge of the skirt.
template <class F>
void add_patch(GridBuilder &to, int quads, float step, const Vector2 &offset, bool skirt, F &&extra) {
  const int side = quads + 1, first = static_cast<int>(to.vertices.size());
  for (int z = 0; z < side; ++z) {
    for (int x = 0; x < side; ++x) to.add(offset + Vector2(x * step, z * step), extra(false));
  }
  const auto at = [&](int x, int z) { return first + z * side + x; };
  for (int z = 0; z < quads; ++z) {
    for (int x = 0; x < quads; ++x) to.quad(at(x, z), at(x + 1, z), at(x + 1, z + 1), at(x, z + 1));
  }
  if (!skirt) return;
  // Clockwise seen from above, so that every wall faces outwards.
  std::vector<int> edge;
  for (int i = 0; i < quads; ++i) edge.push_back(at(i, 0));
  for (int i = 0; i < quads; ++i) edge.push_back(at(quads, i));
  for (int i = 0; i < quads; ++i) edge.push_back(at(quads - i, quads));
  for (int i = 0; i < quads; ++i) edge.push_back(at(0, quads - i));
  std::vector<int> lower;
  for (const int i : edge) lower.push_back(to.add(to.samples[i], extra(true)));
  for (size_t i = 0; i < edge.size(); ++i) {
    const size_t next = (i + 1) % edge.size();
    to.quad(edge[next], edge[i], lower[i], lower[next]);
  }
}

}  // namespace

DtTerrain::~DtTerrain() { clear(); }

void DtTerrain::clear() {
  RenderingServer *rs = RenderingServer::get_singleton();
  const auto free_one = [rs](RID &rid) {
    if (rid.is_valid()) rs->free_rid(rid);
    rid = RID();
  };
  for (Level &level : levels_) {
    for (Slot &s : level.slots) free_one(s.instance);
    level.slots.clear();
  }
  free_one(far_instance_);
  // The materials still name the textures.
  for (Level &level : levels_) {
    level.material.unref();
    free_one(level.heights);
    free_one(level.surfaces);
  }
  free_one(far_heights_);
  free_one(far_surfaces_);
  shown_.clear();
  dirty_.clear();
}

void DtTerrain::make_levels() {
  RenderingServer *rs = RenderingServer::get_singleton();
  GridBuilder grid;
  add_patch(grid, kCells, 1, Vector2(), true, [](bool lower) { return Vector2(lower ? 1 : 0, 0); });
  grid_ = grid.mesh();

  const auto layers = [&](int side, Image::Format format, int bytes) {
    PackedByteArray blank;
    blank.resize(side * side * bytes);
    blank.fill(0);
    const Ref<Image> image = image_of(side, side, false, format, blank);
    TypedArray<Image> images;
    for (int i = 0; i < kSide * kSide; ++i) images.push_back(image);
    return rs->texture_2d_layered_create(images, RenderingServer::TEXTURE_LAYERED_2D_ARRAY);
  };
  for (int lod = 0; lod < kLevels; ++lod) {
    Level &level = levels_[static_cast<size_t>(lod)];
    level.slots = std::vector<Slot>(kSide * kSide);
    level.heights = layers(kBorder, Image::FORMAT_RF, 4);
    level.surfaces = layers(kSamples, Image::FORMAT_RGBA8, 4);
    level.material = tile_material_->duplicate();
    level.material->set_shader_parameter("heights", level.heights);
    level.material->set_shader_parameter("surfaces", level.surfaces);
    level.material->set_shader_parameter("spacing", spacing_of(lod));
    level.material->set_shader_parameter("skirt", kSkirt);
  }
}

void DtTerrain::make_far(const Vector2 &area_size) {
  RenderingServer *rs = RenderingServer::get_singleton();
  // One tile more than the area, so that the edge of the map shows the endless ground outside.
  const auto reach = [](float length) { return static_cast<int>(std::ceil(length / 2 / size_of(kLast))) + 1; };
  map_width_ = 2 * reach(area_size.x);
  map_length_ = 2 * reach(area_size.y);
  map_x_ = -map_width_ / 2;
  map_z_ = -map_length_ / 2;
  const int cells = map_width_ * map_length_ * kMapCells * kMapCells;
  map_heights_.resize(cells * 4);
  map_heights_.fill(0);
  map_surfaces_.resize(cells * 4);
  map_surfaces_.fill(0);
  far_heights_ = rs->texture_2d_create(
      image_of(map_width_ * kMapCells, map_length_ * kMapCells, false, Image::FORMAT_RF, map_heights_));
  far_surfaces_ = rs->texture_2d_create(
      image_of(map_width_ * kMapCells, map_length_ * kMapCells, true, Image::FORMAT_RGBA8, map_surfaces_));

  GridBuilder grid;
  for (int z = -kFarTiles; z < kFarTiles; ++z) {
    for (int x = -kFarTiles; x < kFarTiles; ++x) {
      const int ring = std::max(std::abs(x), std::abs(z));
      const int quads = ring <= kFineFarTiles ? kFarQuads : 1;
      // The shader needs the tile of a vertex: 2 * index, plus 1 on the lower edge of the skirt.
      add_patch(grid, quads, static_cast<float>(kMapCells / quads), Vector2(), ring <= kFineFarTiles + 1,
                [&](bool lower) { return Vector2(2 * x + (lower ? 1 : 0), z); });
    }
  }
  far_mesh_ = grid.mesh();
  far_material_->set_shader_parameter("far_heights", far_heights_);
  far_material_->set_shader_parameter("far_surfaces", far_surfaces_);
  far_material_->set_shader_parameter("far_materials", far_surfaces_);
  far_material_->set_shader_parameter("map_origin", Vector2i(map_x_, map_z_) * kMapCells);
  far_material_->set_shader_parameter("tile_cells", kMapCells);
  far_material_->set_shader_parameter("tile_size", size_of(kLast));
  far_material_->set_shader_parameter("near_radius", kRadius[kLast]);
  far_material_->set_shader_parameter("skirt", kSkirt);

  far_instance_ = rs->instance_create2(far_mesh_->get_rid(), get_world_3d()->get_scenario());
  rs->instance_geometry_set_material_override(far_instance_, far_material_->get_rid());
  rs->instance_geometry_set_cast_shadows_setting(far_instance_, RenderingServer::SHADOW_CASTING_SETTING_OFF);
  rs->instance_set_custom_aabb(far_instance_, AABB(Vector3(-1e5, -100, -1e5), Vector3(2e5, 200, 2e5)));
}

void DtTerrain::setup(DtHost *host, const Vector2 &area_size) {
  ERR_FAIL_COND(host == nullptr || tile_material_.is_null() || far_material_.is_null() || !is_inside_tree());
  clear();
  make_levels();
  make_far(area_size);

  // Steps short enough for the outermost rings to cover the area without gaps.
  const Vector2 half = area_size / 2;
  const double step = kRadius[kLast];
  const int columns = static_cast<int>(std::ceil(area_size.x / step)), rows = static_cast<int>(std::ceil(area_size.y / step));
  for (int row = 0; row < rows; ++row) {
    for (int column = 0; column < columns; ++column) {
      receive(host, Vector3((column + 0.5f) * area_size.x / columns - half.x, 0, (row + 0.5f) * area_size.y / rows - half.y),
              true);
    }
  }
  map_uploaded_ = 0;
  upload_far();
}

void DtTerrain::set_look(const StringName &parameter, const Variant &value) {
  for (Level &level : levels_) {
    if (level.material.is_valid()) level.material->set_shader_parameter(parameter, value);
  }
  if (far_material_.is_valid()) far_material_->set_shader_parameter(parameter, value);
}

void DtTerrain::update(DtHost *host, const Vector3 &viewer) {
  if (host == nullptr || !far_instance_.is_valid()) return;
  teleported_ = 0;
  receive(host, viewer, ground_distance(viewer, viewer_) > kJump);
  upload_slots();
  upload_far();
  if (received_ > 0 || ground_distance(viewer, selected_from_) > kReselect) select(viewer);
}

void DtTerrain::receive(DtHost *host, const Vector3 &viewer, bool everything) {
  viewer_ = viewer;
  received_ = 0;
  tiles_.resize(kTilesPerFrame);
  int count = 0;
  do {
    count = dt_take_tiles(host->sim(), to_core(viewer), tiles_.data(), kTilesPerFrame);
    for (int i = 0; i < count; ++i) store(tiles_[static_cast<size_t>(i)]);
    received_ += count;
  } while (everything && count == kTilesPerFrame);
}

bool DtTerrain::held(const Place &p) {
  const Slot &s = slot(p);
  return s.held && s.tx == p.tx && s.tz == p.tz;
}

void DtTerrain::store(const dt_tile &tile) {
  if (tile.lod == kLast) store_far(tile);
  // Such a tile comes only for the far map, and its slot may belong to one around the viewer.
  if (nearest(viewer_, tile.lod, tile.tx, tile.tz) > kForget * kRadius[tile.lod]) return;
  const Place place{tile.lod, tile.tx, tile.tz};
  Slot &s = slot(place);
  const bool same = held(place);
  s.tx = tile.tx;
  s.tz = tile.tz;
  s.held = true;
  s.low = *std::min_element(tile.height, tile.height + kSamples * kSamples);
  s.high = *std::max_element(tile.height, tile.height + kSamples * kSamples);
  const auto at = [&](int x, int z) -> float & { return s.height[static_cast<size_t>((z + 1) * kBorder + x + 1)]; };
  for (int z = 0; z < kSamples; ++z) std::copy_n(tile.height + z * kSamples, kSamples, &at(0, z));
  if (!same) {
    for (int i = 0; i < kSamples; ++i) {
      at(-1, i) = 2 * at(0, i) - at(1, i);
      at(kSamples, i) = 2 * at(kSamples - 1, i) - at(kSamples - 2, i);
      at(i, -1) = 2 * at(i, 0) - at(i, 1);
      at(i, kSamples) = 2 * at(i, kSamples - 1) - at(i, kSamples - 2);
    }
  }
  if (!s.dirty) dirty_.push_back(place);
  s.dirty = true;
  join({place.lod, place.tx - 1, place.tz}, place, true);
  join(place, {place.lod, place.tx + 1, place.tz}, true);
  join({place.lod, place.tx, place.tz - 1}, place, false);
  join(place, {place.lod, place.tx, place.tz + 1}, false);

  PackedByteArray bytes;
  bytes.resize(kSamples * kSamples * 4);
  std::memcpy(bytes.ptrw(), tile.surface, static_cast<size_t>(bytes.size()));
  RenderingServer::get_singleton()->texture_2d_update(
      levels_[tile.lod].surfaces, image_of(kSamples, kSamples, false, Image::FORMAT_RGBA8, bytes),
      layer(tile.tx, tile.tz));
}

// Gives two neighbours the samples just beyond their common edge; b follows a.
void DtTerrain::join(const Place &a, const Place &b, bool along_x) {
  if (!held(a) || !held(b)) return;
  Slot &first = slot(a), &second = slot(b);
  bool first_changed = false, second_changed = false;
  const auto at = [&](Slot &s, int along, int across) -> float & {
    const int x = along_x ? along : across, z = along_x ? across : along;
    return s.height[static_cast<size_t>((z + 1) * kBorder + x + 1)];
  };
  const auto copy = [](float &to, float from, bool &changed) {
    changed |= to != from;
    to = from;
  };
  for (int i = 0; i < kSamples; ++i) {
    copy(at(first, kSamples, i), at(second, 1, i), first_changed);
    copy(at(second, -1, i), at(first, kSamples - 2, i), second_changed);
  }
  const auto mark = [&](Slot &s, const Place &p) {
    if (!s.dirty) dirty_.push_back(p);
    s.dirty = true;
  };
  if (first_changed) mark(first, a);
  if (second_changed) mark(second, b);
}

void DtTerrain::store_far(const dt_tile &tile) {
  const int column = tile.tx - map_x_, row = tile.tz - map_z_;
  if (column < 0 || column >= map_width_ || row < 0 || row >= map_length_) return;
  constexpr int kStride = kCells / kMapCells;
  float *heights = reinterpret_cast<float *>(map_heights_.ptrw());
  uint8_t *surfaces = map_surfaces_.ptrw();
  for (int z = 0; z < kMapCells; ++z) {
    for (int x = 0; x < kMapCells; ++x) {
      const int from = (z * kSamples + x) * kStride;
      const int to = (row * kMapCells + z) * map_width_ * kMapCells + column * kMapCells + x;
      heights[to] = tile.height[from];
      std::copy_n(tile.surface + 4 * from, 4, surfaces + 4 * to);
    }
  }
  map_changed_ = true;
}

void DtTerrain::upload_slots() {
  RenderingServer *rs = RenderingServer::get_singleton();
  for (const Place &p : dirty_) {
    Slot &s = slot(p);
    if (!s.dirty) continue;
    s.dirty = false;
    PackedByteArray bytes;
    bytes.resize(static_cast<int64_t>(sizeof(s.height)));
    std::memcpy(bytes.ptrw(), s.height.data(), sizeof(s.height));
    rs->texture_2d_update(levels_[static_cast<size_t>(p.lod)].heights,
                          image_of(kBorder, kBorder, false, Image::FORMAT_RF, bytes), layer(s.tx, s.tz));
  }
  dirty_.clear();
}

void DtTerrain::upload_far() {
  const uint64_t now = Time::get_singleton()->get_ticks_msec();
  if (!map_changed_ || (map_uploaded_ != 0 && now - map_uploaded_ < kMapInterval)) return;
  map_changed_ = false;
  map_uploaded_ = now;
  RenderingServer *rs = RenderingServer::get_singleton();
  const int width = map_width_ * kMapCells, length = map_length_ * kMapCells;
  rs->texture_2d_update(far_heights_, image_of(width, length, false, Image::FORMAT_RF, map_heights_), 0);
  rs->texture_2d_update(far_surfaces_, image_of(width, length, true, Image::FORMAT_RGBA8, map_surfaces_), 0);
}

// Whether the ground of this tile can be drawn from it or from finer tiles.
bool DtTerrain::ready(const Place &p) {
  if (held(p)) return true;
  if (p.lod == 0) return false;
  for (int i = 0; i < 4; ++i) {
    if (!ready({p.lod - 1, 2 * p.tx + i % 2, 2 * p.tz + i / 2})) return false;
  }
  return true;
}

void DtTerrain::draw_tree(const Place &p, const Vector3 &viewer) {
  const bool whole = held(p);
  if (p.lod > 0) {
    const Place children[4] = {{p.lod - 1, 2 * p.tx, 2 * p.tz}, {p.lod - 1, 2 * p.tx + 1, 2 * p.tz},
                               {p.lod - 1, 2 * p.tx, 2 * p.tz + 1}, {p.lod - 1, 2 * p.tx + 1, 2 * p.tz + 1}};
    const bool close = nearest(viewer, p.lod, p.tx, p.tz) < kRadius[p.lod - 1];
    // Beyond its ring a tile is no longer updated and may show the ground as it was long ago.
    const auto usable = [&](const Place &c) {
      return nearest(viewer, c.lod, c.tx, c.tz) < kRadius[c.lod] + kFresh && ready(c);
    };
    if (!whole || (close && std::all_of(children, children + 4, usable))) {
      for (const Place &c : children) draw_tree(c, viewer);
      return;
    }
  }
  if (whole) draw(p);
}

void DtTerrain::draw(const Place &p) {
  RenderingServer *rs = RenderingServer::get_singleton();
  const Level &level = levels_[static_cast<size_t>(p.lod)];
  Slot &s = slot(p);
  if (!s.instance.is_valid()) {
    s.instance = rs->instance_create2(grid_->get_rid(), get_world_3d()->get_scenario());
    rs->instance_geometry_set_material_override(s.instance, level.material->get_rid());
    // Beyond 30 m the shadow of a rut is narrower than the cells that make it.
    if (p.lod > 1) {
      rs->instance_geometry_set_cast_shadows_setting(s.instance, RenderingServer::SHADOW_CASTING_SETTING_OFF);
    }
  }
  const float spacing = static_cast<float>(spacing_of(p.lod)), size = static_cast<float>(size_of(p.lod));
  rs->instance_set_transform(s.instance, Transform3D(Basis::from_scale(Vector3(spacing, 1, spacing)),
                                                     Vector3(p.tx * size, 0, p.tz * size)));
  rs->instance_set_custom_aabb(s.instance,
                               AABB(Vector3(0, s.low - kSkirt, 0), Vector3(kCells, s.high - s.low + kSkirt, kCells)));
  if (!s.shown || s.drawn_tx != p.tx || s.drawn_tz != p.tz) {
    rs->instance_teleport(s.instance);
    ++teleported_;
  }
  s.drawn_tx = p.tx;
  s.drawn_tz = p.tz;
  if (!s.shown) rs->instance_set_visible(s.instance, true);
  s.shown = true;
  s.wanted = selection_;
  drawn_.push_back(p);
}

void DtTerrain::select(const Vector3 &viewer) {
  selected_from_ = viewer;
  ++selection_;
  drawn_.clear();
  const double size = size_of(kLast), radius = kRadius[kLast];
  const auto tile = [size](double at) { return static_cast<int>(std::floor(at / size)); };
  for (int z = tile(viewer.z - radius); z <= tile(viewer.z + radius); ++z) {
    for (int x = tile(viewer.x - radius); x <= tile(viewer.x + radius); ++x) {
      if (nearest(viewer, kLast, x, z) < radius) draw_tree({kLast, x, z}, viewer);
    }
  }
  for (const Place &p : shown_) {
    Slot &s = slot(p);
    if (s.wanted == selection_ || !s.shown) continue;
    s.shown = false;
    RenderingServer::get_singleton()->instance_set_visible(s.instance, false);
  }
  shown_.swap(drawn_);
  far_material_->set_shader_parameter("viewer", Vector2(viewer.x, viewer.z));
}

void DtTerrain::_bind_methods() {
  ClassDB::bind_method(D_METHOD("setup", "host", "area_size"), &DtTerrain::setup);
  ClassDB::bind_method(D_METHOD("update", "host", "viewer"), &DtTerrain::update);
  ClassDB::bind_method(D_METHOD("set_look", "parameter", "value"), &DtTerrain::set_look);
  ClassDB::bind_method(D_METHOD("get_drawn_tiles"), &DtTerrain::get_drawn_tiles);
  ClassDB::bind_method(D_METHOD("get_teleported"), &DtTerrain::get_teleported);
  ClassDB::bind_method(D_METHOD("get_received_tiles"), &DtTerrain::get_received_tiles);
  ClassDB::bind_method(D_METHOD("set_tile_material", "material"), &DtTerrain::set_tile_material);
  ClassDB::bind_method(D_METHOD("get_tile_material"), &DtTerrain::get_tile_material);
  ClassDB::bind_method(D_METHOD("set_far_material", "material"), &DtTerrain::set_far_material);
  ClassDB::bind_method(D_METHOD("get_far_material"), &DtTerrain::get_far_material);
  ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "tile_material", PROPERTY_HINT_RESOURCE_TYPE, "ShaderMaterial"),
               "set_tile_material", "get_tile_material");
  ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "far_material", PROPERTY_HINT_RESOURCE_TYPE, "ShaderMaterial"),
               "set_far_material", "get_far_material");
}
