#include "dt_dirt.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/core/class_db.hpp>

#include "convert.h"

using namespace godot;

namespace {

constexpr float kCell = 0.05f;        // m
constexpr float kInterval = 0.12f;    // s between two looks at the slow changes
constexpr float kDryingTime = 75;     // s at walking pace
constexpr int kMostParts = 400000;    // triangles of the shell

float saturate(float v) { return std::clamp(v, 0.0f, 1.0f); }

uint32_t hash(int x, int y, int z, uint32_t seed) {
  uint32_t h = seed + static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u +
               static_cast<uint32_t>(z) * 2147483647u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return h ^ (h >> 16);
}

float unit(uint32_t h) { return static_cast<float>(h & 0xffffff) / 16777216.0f; }

float value_noise(Vector3 p, int period, uint32_t seed) {
  p *= static_cast<float>(period);
  const int x = static_cast<int>(p.x), y = static_cast<int>(p.y), z = static_cast<int>(p.z);
  const auto smooth = [](float f) { return f * f * (3 - 2 * f); };
  const float fx = smooth(p.x - x), fy = smooth(p.y - y), fz = smooth(p.z - z);
  float sum = 0;
  for (int i = 0; i < 8; ++i) {
    const int dx = i & 1, dy = (i >> 1) & 1, dz = i >> 2;
    sum += (dx ? fx : 1 - fx) * (dy ? fy : 1 - fy) * (dz ? fz : 1 - fz) *
           unit(hash((x + dx) % period, (y + dy) % period, (z + dz) % period, seed));
  }
  return sum;
}

// 1 in the middle of a blob, 0 outside; blobs of different size, one per cell.
float blob_noise(Vector3 p, int period, float smallest, float largest, uint32_t seed) {
  p *= static_cast<float>(period);
  const int x = static_cast<int>(p.x), y = static_cast<int>(p.y), z = static_cast<int>(p.z);
  float best = 0;
  for (int dz = -1; dz <= 1; ++dz)
    for (int dy = -1; dy <= 1; ++dy)
      for (int dx = -1; dx <= 1; ++dx) {
        const uint32_t h = hash((x + dx + period) % period, (y + dy + period) % period, (z + dz + period) % period, seed);
        const Vector3 at(x + dx + unit(h), y + dy + unit(h * 31337u), z + dz + unit(h * 7919u));
        const float size = Math::lerp(smallest, largest, std::pow(unit(h * 104729u), 3.0f));
        best = std::max(best, 1 - (p - at).length() / size);
      }
  return best;
}

Ref<ImageTexture3D> make_texture(int nx, int ny, int nz, const std::vector<uint8_t> &bytes, const Ref<ImageTexture3D> &old) {
  TypedArray<Ref<Image>> slices;
  const size_t slice = static_cast<size_t>(nx) * ny * 4;
  for (int z = 0; z < nz; ++z) {
    PackedByteArray data;
    data.resize(static_cast<int64_t>(slice));
    std::copy_n(bytes.data() + slice * z, slice, data.ptrw());
    slices.push_back(Image::create_from_data(nx, ny, false, Image::FORMAT_RGBA8, data));
  }
  if (old.is_valid()) {
    old->update(slices);
    return old;
  }
  Ref<ImageTexture3D> texture;
  texture.instantiate();
  texture->create(Image::FORMAT_RGBA8, nx, ny, nz, false, slices);
  return texture;
}

}  // namespace

void DtDirt::add_mesh(const Ref<Mesh> &mesh, const Transform3D &to_body, bool thick) {
  ERR_FAIL_COND(mesh.is_null());
  const PackedVector3Array faces = mesh->get_faces();
  for (int64_t i = 0; i + 2 < faces.size(); i += 3) {
    const std::array<Vector3, 3> t = {to_body.xform(faces[i]), to_body.xform(faces[i + 1]), to_body.xform(faces[i + 2])};
    triangles_.push_back(t);
    if (thick) thick_.push_back(t);
  }
}

void DtDirt::finish() {
  ERR_FAIL_COND(triangles_.empty());
  AABB box(triangles_[0][0], Vector3());
  for (const auto &t : triangles_)
    for (const Vector3 &p : t) box.expand_to(p);
  box = box.grow(3 * kCell);
  origin_ = box.position;
  nx_ = static_cast<int>(std::ceil(box.size.x / kCell));
  ny_ = static_cast<int>(std::ceil(box.size.y / kCell));
  nz_ = static_cast<int>(std::ceil(box.size.z / kCell));
  const size_t count = static_cast<size_t>(nx_) * ny_ * nz_;
  solid_.assign(count, 0);
  cells_.assign(count, {});
  for (const auto &t : triangles_) {
    const Vector3 u = t[1] - t[0], v = t[2] - t[0];
    const int steps = 1 + static_cast<int>(std::max({u.length(), v.length(), (t[2] - t[1]).length()}) / (0.4f * kCell));
    for (int i = 0; i <= steps; ++i)
      for (int j = 0; i + j <= steps; ++j) {
        const int cell = cell_at(t[0] + u * (static_cast<float>(i) / steps) + v * (static_cast<float>(j) / steps));
        if (cell >= 0) solid_[static_cast<size_t>(cell)] = 1;
      }
  }
  near_.clear();
  for (int z = 1; z < nz_ - 1; ++z)
    for (int y = 1; y < ny_ - 1; ++y)
      for (int x = 1; x < nx_ - 1; ++x) {
        const int cell = (z * ny_ + y) * nx_ + x;
        if (solid_[static_cast<size_t>(cell)]) continue;
        bool near = false;
        for (int dz = -1; dz <= 1 && !near; ++dz)
          for (int dy = -1; dy <= 1 && !near; ++dy)
            for (int dx = -1; dx <= 1 && !near; ++dx)
              near = solid_[static_cast<size_t>(cell + (dz * ny_ + dy) * nx_ + dx)] != 0;
        if (near) near_.push_back(cell);
      }
  triangles_ = {};
  upload();
}

void DtDirt::clean() {
  std::fill(cells_.begin(), cells_.end(), Cell{});
  wheels_ = {};
  changed_ = true;
}

int DtDirt::cell_at(const Vector3 &p) const {
  const Vector3 c = (p - origin_) / kCell;
  if (!(c.x >= 0 && c.y >= 0 && c.z >= 0 && c.x < nx_ && c.y < ny_ && c.z < nz_)) return -1;
  return (static_cast<int>(c.z) * ny_ + static_cast<int>(c.y)) * nx_ + static_cast<int>(c.x);
}

bool DtDirt::strike(Vector3 position, Vector3 velocity, float seconds, Hit *out) const {
  const float speed = velocity.length();
  if (speed < 0.1f) return false;
  const float dt = 0.7f * kCell / speed;
  const Vector3 middle = origin_ + get_box_size() * 0.5f;
  int free = -1;
  Vector3 at = position;
  const int steps = std::min(static_cast<int>(seconds / dt), 220);
  for (int i = 0; i < steps; ++i) {
    velocity.y -= 9.81f * dt;
    at += velocity * dt;
    const int cell = cell_at(at);
    if (cell < 0) {
      if (free >= 0 || velocity.dot(middle - at) < 0) return false;
      continue;
    }
    if (!solid_[static_cast<size_t>(cell)]) {
      free = cell;
    } else if (free >= 0) {
      *out = {(i + 1) * dt, free, at - velocity * dt};
      return true;
    }
  }
  return false;
}

void DtDirt::stick(int cell, float mud, float dust, float water) {
  if (cell < 0) return;
  const int x = cell % nx_, y = cell / nx_ % ny_, z = cell / nx_ / ny_;
  for (int dz = -1; dz <= 1; ++dz)
    for (int dy = -1; dy <= 1; ++dy)
      for (int dx = -1; dx <= 1; ++dx) {
        if (x + dx < 0 || y + dy < 0 || z + dz < 0 || x + dx >= nx_ || y + dy >= ny_ || z + dz >= nz_) continue;
        const size_t i = static_cast<size_t>(cell + (dz * ny_ + dy) * nx_ + dx);
        if (solid_[i]) continue;
        constexpr float kShare[4] = {1, 0.55f, 0.3f, 0.15f};
        const float share = kShare[std::abs(dx) + std::abs(dy) + std::abs(dz)];
        Cell &c = cells_[i];
        const float added = share * mud * (1 - c.mud);
        // The outside is what shows, so fresh mud wets an old dry crust quickly.
        c.wet += (1 - c.wet) * saturate(6 * added / (c.mud + added + 0.02f));
        c.mud += added;
        c.dust += share * dust * (1 - c.dust);
        c.dust *= 1 - saturate(share * (2 * mud + water));
        c.mud *= 1 - saturate(share * water);
        if (water > 0) c.wet = std::max(c.wet, saturate(share * water * 5));
      }
  changed_ = true;
}

void DtDirt::update(DtHost *host) {
  ERR_FAIL_NULL(host);
  if (nx_ == 0) return;
  const dt_frame &frame = host->frame();
  const Vector3 at = to_godot(frame.body.pos);
  if (time_ < 0) start_ = last_ = at;
  const float dt = time_ < 0 ? 0 : static_cast<float>(frame.time - time_);
  // A second reset or a new replay puts the truck back to the start in one step.
  const float jump = (at - last_ - to_godot(frame.velocity) * dt).length();
  const Vector3 from_start = at - start_;
  if (dt < 0 || (jump > 1 && Vector2(from_start.x, from_start.z).length() < 2)) clean();
  time_ = frame.time;
  last_ = at;
  if (dt > 0) update_wheels(frame, std::min(dt, 0.1f));
  look_at_ground(host, frame);
  if (dt < 0 || shown_ < 0) shown_ = time_;
  const float since = static_cast<float>(time_ - shown_);
  if (since >= kInterval) {
    shown_ = time_;
    dip(frame, std::min(since, 0.5f));
    dry(frame, std::min(since, 0.5f));
    if (changed_) upload();
  }
}

// The core answers between two of its ticks, so a frame asks for a few heights only.
void DtDirt::look_at_ground(DtHost *host, const dt_frame &frame) {
  bool deep = frame.underbody_depth > 0;
  for (const dt_wheel &w : frame.wheel) deep = deep || w.sinkage > 0.16f;
  if (!deep) {
    looked_ = 0;
    return;
  }
  const Transform3D body = to_godot(frame.body);
  const Vector3 size = get_box_size();
  for (int n = 0; n < 6; ++n, ++looked_) {
    const int i = looked_ % kAcross, k = looked_ / kAcross % kAlong;
    const Vector3 p = body.xform(origin_ + Vector3(size.x * i / (kAcross - 1), 0, size.z * k / (kAlong - 1)));
    ground_[i][k] = dt_ground_height(host->sim(), p.x, p.z);
  }
}

void DtDirt::dip(const dt_frame &frame, float dt) {
  if (looked_ < kAcross * kAlong) return;
  float mud = 0;
  for (const dt_wheel &w : frame.wheel) {
    if (w.contact && (w.material == DT_MATERIAL_WET_MUD || w.material == DT_MATERIAL_FIRM_MUD)) mud += 0.25f;
  }
  const Transform3D body = to_godot(frame.body);
  for (const int cell : near_) {
    const int x = cell % nx_, y = cell / nx_ % ny_, z = cell / nx_ / ny_;
    const Vector3 share((x + 0.5f) / nx_, 0, (z + 0.5f) / nz_);
    const float a = share.x * (kAcross - 1), b = share.z * (kAlong - 1);
    const int i = std::min(static_cast<int>(a), kAcross - 2), k = std::min(static_cast<int>(b), kAlong - 2);
    const float ground = Math::lerp(Math::lerp(ground_[i][k], ground_[i][k + 1], b - k),
                                    Math::lerp(ground_[i + 1][k], ground_[i + 1][k + 1], b - k), a - i);
    const float under = ground - body.xform(origin_ + Vector3(x + 0.5f, y + 0.5f, z + 0.5f) * kCell).y;
    if (under <= 0) continue;
    Cell &c = cells_[static_cast<size_t>(cell)];
    c.mud += (0.85f * mud - c.mud) * (c.mud < 0.85f * mud ? saturate(4 * dt) : 0);
    c.wet += (mud - c.wet) * (c.wet < mud ? saturate(8 * dt) : 0);
    c.dust += (1 - mud) * (1 - c.dust) * saturate(dt);
    changed_ = true;
  }
}

void DtDirt::dry(const dt_frame &frame, float dt) {
  const float drying = std::exp(-dt / kDryingTime * (1 + frame.speed_kmh / 60));
  for (const int cell : near_) {
    Cell &c = cells_[static_cast<size_t>(cell)];
    if (c.mud < 0.004f && c.dust < 0.004f) continue;
    c.wet *= drying;
    // Thick wet mud slides off under its own weight.
    c.mud -= dt * 0.05f * c.wet * std::max(0.0f, c.mud - 0.75f);
    changed_ = true;
  }
}

void DtDirt::update_wheels(const dt_frame &frame, float dt) {
  for (size_t i = 0; i < 4; ++i) {
    const dt_wheel &w = frame.wheel[i];
    WheelDirt &d = wheels_[i];
    const float turning = saturate((frame.speed_kmh / 3.6f + w.slip_speed) / 8);
    const float drying = std::exp(-dt / kDryingTime * (1 + frame.speed_kmh / 60));
    const bool wet = w.material == DT_MATERIAL_WET_MUD, firm = w.material == DT_MATERIAL_FIRM_MUD;
    d.fill += (w.tread_fill - d.fill) * saturate(6 * dt);
    d.wet *= drying;
    if (w.contact && (wet || firm)) {
      const float reach = std::max(w.sinkage, 0.02f) + (wet ? 0.05f : 0.02f);
      const float share = saturate((wet ? 2.5f : 1.0f) * dt * (0.1f + turning));
      d.coat += ((wet ? 1.0f : 0.75f) - d.coat) * share;
      d.wet += ((wet ? 1.0f : 0.45f) - d.wet) * share;
      d.dust *= 1 - share;
      if (reach > d.depth) d.depth += (reach - d.depth) * share;
    } else if (w.contact) {
      // Hard ground scrubs the mud off and leaves dust.
      d.coat *= std::exp(-dt * turning * (d.coat > 0.35f ? 0.12f : 0.01f));
      d.wet *= std::exp(-dt * turning * 0.08f);
      d.dust += (saturate(1 - d.wet) - d.dust) * saturate(dt * 0.15f * turning);
    }
    if (w.water_depth > 0.02f && w.contact) {
      const float washed = std::exp(-dt * 1.5f * turning);
      d.coat *= washed;
      d.dust *= washed;
      d.wet = 1;
    }
  }
}

void DtDirt::upload() {
  std::vector<uint8_t> bytes(cells_.size() * 4);
  for (size_t i = 0; i < cells_.size(); ++i) {
    if (solid_[i]) continue;
    const Cell &c = cells_[i];
    bytes[4 * i] = static_cast<uint8_t>(255 * saturate(c.mud) + 0.5f);
    bytes[4 * i + 1] = static_cast<uint8_t>(255 * saturate(c.wet) + 0.5f);
    bytes[4 * i + 2] = static_cast<uint8_t>(255 * saturate(c.dust) + 0.5f);
    bytes[4 * i + 3] = 255;
  }
  texture_ = make_texture(nx_, ny_, nz_, bytes, texture_);
  changed_ = false;
}

Vector3 DtDirt::get_box_size() const { return Vector3(nx_, ny_, nz_) * kCell; }

Vector4 DtDirt::get_wheel_dirt(int index) const {
  ERR_FAIL_INDEX_V(index, 4, Vector4());
  const WheelDirt &d = wheels_[static_cast<size_t>(index)];
  return {d.coat, d.wet, d.dust, d.fill};
}

float DtDirt::get_wheel_depth(int index) const {
  ERR_FAIL_INDEX_V(index, 4, 0);
  return wheels_[static_cast<size_t>(index)].depth;
}

float DtDirt::get_mean_thickness() const {
  double sum = 0;
  for (const int cell : near_) sum += cells_[static_cast<size_t>(cell)].mud;
  return near_.empty() ? 0 : static_cast<float>(sum / near_.size());
}

Ref<ArrayMesh> DtDirt::make_shell(float longest_edge) const {
  // Halving the longest edge until all are short keeps neighbours that share an edge together.
  std::vector<std::array<Vector3, 3>> open = thick_, small;
  while (!open.empty() && small.size() + open.size() < kMostParts) {
    const std::array<Vector3, 3> t = open.back();
    open.pop_back();
    float longest = longest_edge;
    int split = -1;
    for (int i = 0; i < 3; ++i) {
      const float length = t[i].distance_to(t[(i + 1) % 3]);
      if (length > longest) longest = length, split = i;
    }
    if (split < 0) {
      small.push_back(t);
      continue;
    }
    const Vector3 a = t[split], b = t[(split + 1) % 3], c = t[(split + 2) % 3], middle = (a + b) * 0.5f;
    open.push_back({a, middle, c});
    open.push_back({middle, b, c});
  }

  std::map<std::tuple<int, int, int>, int> known;
  PackedVector3Array points, normals;
  PackedInt32Array indices;
  for (const auto &t : small) {
    const Vector3 normal = (t[2] - t[0]).cross(t[1] - t[0]);
    if (normal.length_squared() < 1e-14f) continue;
    for (const Vector3 &p : t) {
      const auto round = [](float v) { return static_cast<int>(std::lround(v * 1000)); };
      const auto [entry, fresh] = known.try_emplace({round(p.x), round(p.y), round(p.z)}, static_cast<int>(points.size()));
      if (fresh) {
        points.push_back(p);
        normals.push_back(Vector3());
      }
      normals[entry->second] += normal;
      indices.push_back(entry->second);
    }
  }
  Ref<ArrayMesh> mesh;
  mesh.instantiate();
  if (points.is_empty()) return mesh;
  for (int64_t i = 0; i < normals.size(); ++i) normals[i] = normals[i].normalized();
  Array arrays;
  arrays.resize(Mesh::ARRAY_MAX);
  arrays[Mesh::ARRAY_VERTEX] = points;
  arrays[Mesh::ARRAY_NORMAL] = normals;
  arrays[Mesh::ARRAY_INDEX] = indices;
  mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arrays);
  return mesh;
}

Ref<ImageTexture3D> DtDirt::make_noise() {
  constexpr int kSize = 64;
  std::vector<uint8_t> bytes(static_cast<size_t>(kSize) * kSize * kSize * 4);
  uint8_t *to = bytes.data();
  for (int z = 0; z < kSize; ++z)
    for (int y = 0; y < kSize; ++y)
      for (int x = 0; x < kSize; ++x, to += 4) {
        const Vector3 p = Vector3(x + 0.5f, y + 0.5f, z + 0.5f) / kSize;
        const float coarse = 0.55f * value_noise(p, 4, 1) + 0.28f * value_noise(p, 8, 2) + 0.17f * value_noise(p, 16, 3);
        const float fine = 0.5f * value_noise(p, 12, 4) + 0.3f * value_noise(p, 24, 5) + 0.2f * value_noise(p, 32, 6);
        const auto byte = [](float v) { return static_cast<uint8_t>(255 * saturate(v) + 0.5f); };
        to[0] = byte(0.5f + 1.5f * (coarse - 0.5f));
        to[1] = byte(blob_noise(p, 7, 0.2f, 0.95f, 7));
        to[2] = byte(0.5f + 1.5f * (fine - 0.5f));
        to[3] = byte(blob_noise(p, 14, 0.4f, 1.0f, 8));
      }
  return make_texture(kSize, kSize, kSize, bytes, {});
}

void DtDirt::_bind_methods() {
  ClassDB::bind_method(D_METHOD("add_mesh", "mesh", "to_body", "thick"), &DtDirt::add_mesh);
  ClassDB::bind_method(D_METHOD("finish"), &DtDirt::finish);
  ClassDB::bind_method(D_METHOD("update", "host"), &DtDirt::update);
  ClassDB::bind_method(D_METHOD("clean"), &DtDirt::clean);
  ClassDB::bind_method(D_METHOD("get_texture"), &DtDirt::get_texture);
  ClassDB::bind_method(D_METHOD("get_box_position"), &DtDirt::get_box_position);
  ClassDB::bind_method(D_METHOD("get_box_size"), &DtDirt::get_box_size);
  ClassDB::bind_method(D_METHOD("make_shell", "longest_edge"), &DtDirt::make_shell);
  ClassDB::bind_method(D_METHOD("get_wheel_dirt", "index"), &DtDirt::get_wheel_dirt);
  ClassDB::bind_method(D_METHOD("get_wheel_depth", "index"), &DtDirt::get_wheel_depth);
  ClassDB::bind_method(D_METHOD("get_mean_thickness"), &DtDirt::get_mean_thickness);
  ClassDB::bind_static_method("DtDirt", D_METHOD("make_noise"), &DtDirt::make_noise);
}
