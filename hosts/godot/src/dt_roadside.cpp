#include "dt_roadside.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/typed_array.hpp>

using namespace godot;

namespace {

constexpr float kCell = 0.45f;   // m, holds at most one tuft and one stone
constexpr int kChunk = 60;       // cells
constexpr float kFlare = 25;     // m over which the way widens to the field
constexpr float kStakes = 10;    // m
constexpr float kStakeOff = 0.3f;  // m from the edge

float smooth(float from, float to, float v) {
  const float t = std::clamp((v - from) / (to - from), 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

float number(int x, int z, uint32_t kind) {
  uint32_t h = static_cast<uint32_t>(x) * 0x8da6b343u ^ static_cast<uint32_t>(z) * 0xd8163841u ^ kind * 0xcb1ab31fu;
  h = (h ^ (h >> 15)) * 0x2c1b3c6du;
  h = (h ^ (h >> 12)) * 0x297a2d39u;
  return static_cast<float>((h ^ (h >> 15)) >> 8) / 16777216.0f;
}

// Smooth noise 0..1 whose spots are about `size` large.
float patches(float x, float z, float size, uint32_t kind) {
  const float u = x / size, v = z / size;
  const int i = static_cast<int>(std::floor(u)), k = static_cast<int>(std::floor(v));
  const float a = smooth(0, 1, u - static_cast<float>(i)), b = smooth(0, 1, v - static_cast<float>(k));
  const float near_row = number(i, k, kind) * (1 - a) + number(i + 1, k, kind) * a;
  const float far_row = number(i, k + 1, kind) * (1 - a) + number(i + 1, k + 1, kind) * a;
  return near_row * (1 - b) + far_row * b;
}

struct Area {
  float half_width, half_length, half_straight, turn, half_lane, half_field, field_end;

  explicit Area(const Dictionary &in) {
    const Dictionary field = in["field"];
    half_width = static_cast<float>(in["width_m"]) / 2;
    half_length = static_cast<float>(in["length_m"]) / 2;
    half_straight = static_cast<float>(in["straight_m"]) / 2;
    turn = in["turn_radius_m"];
    half_lane = static_cast<float>(in["lane_m"]) / 2;
    half_field = static_cast<float>(field["width_m"]) / 2;
    field_end = static_cast<float>(field["length_m"]) / 2;
  }

  float from_lane(float x, float z) const {
    const float past = std::max(std::abs(z) - half_straight, 0.0f);
    return std::abs(std::sqrt(x * x + past * past) - turn) - half_lane;
  }
  // Half the width of the field and of the way that leads to it from both turns of the lane.
  float half_way(float z) const {
    return half_lane + (half_field - half_lane) * (1 - smooth(field_end, field_end + kFlare, std::abs(z)));
  }
  float from_way(float x, float z) const {
    const float past = std::abs(z) - half_straight - turn;
    return std::max(std::abs(x) - half_way(z), past);
  }
  float outside(float x, float z) const { return std::min(from_lane(x, z), from_way(x, z)); }
};

void append(PackedFloat32Array &to, const Transform3D &at, float a, float b, float c) {
  const int64_t from = to.size();
  to.resize(from + 16);
  float *out = to.ptrw() + from;
  for (int row = 0; row < 3; ++row) {
    for (int column = 0; column < 3; ++column) *out++ = at.basis[row][column];
    *out++ = at.origin[row];
  }
  *out++ = a;
  *out++ = b;
  *out++ = c;
  *out++ = 0;
}

}  // namespace

float DtRoadside::outside(const Dictionary &area, float x, float z) { return Area(area).outside(x, z); }

Dictionary DtRoadside::scatter(DtHost *host, const Dictionary &in) {
  Dictionary out;
  ERR_FAIL_NULL_V(host, out);
  const Area area(in);
  const auto ground = [&](float x, float z) { return dt_ground_height(host->sim(), x, z); };

  TypedArray<Dictionary> chunks;
  const float side = kCell * kChunk;
  const int across = static_cast<int>(std::ceil(area.half_width / side)), along = static_cast<int>(std::ceil(area.half_length / side));
  for (int row = -along; row < along; ++row) {
    for (int column = -across; column < across; ++column) {
      const Vector3 origin((static_cast<float>(column) + 0.5f) * side, 0, (static_cast<float>(row) + 0.5f) * side);
      if (area.outside(origin.x, origin.z) > kFarthest + side) continue;
      PackedFloat32Array tufts, stones;
      for (int k = row * kChunk; k < (row + 1) * kChunk; ++k) {
        for (int i = column * kChunk; i < (column + 1) * kChunk; ++i) {
          const float x = (static_cast<float>(i) + number(i, k, 1)) * kCell, z = (static_cast<float>(k) + number(i, k, 2)) * kCell;
          const float off = area.outside(x, z);
          if (off < kNearest || off > kFarthest || std::abs(x) > area.half_width || std::abs(z) > area.half_length) continue;
          const float fade = 1 - smooth(kFarthest * 0.5f, kFarthest, off);
          // Seeds fall close to where grass already stands: thick clumps, bare ground between them and few loners.
          const float clump = smooth(0.44f, 0.68f, 0.45f * patches(x, z, 6.5f, 3) + 0.35f * patches(x, z, 2.3f, 4) + 0.2f * patches(x, z, 1.1f, 14));
          const float a = number(i, k, 5), b = number(i, k, 6), turn = 6.2831853f * number(i, k, 7);
          if (number(i, k, 8) < fade * (0.012f + 0.05f * std::exp(-off / 5) + 1.25f * std::exp(-off / 13) * clump)) {
            const float high = (0.09f + 0.16f * a * a + 0.27f * clump * (0.3f + 0.7f * a)) * (1 - 0.3f * smooth(1.5f, 0, off));
            const Vector3 at(x, ground(x, z), z);
            append(tufts, Transform3D(Basis(Vector3(0, 1, 0), turn).scaled(Vector3(1, 1, 1) * high), at - origin), a, b,
                   smooth(0.45f, 0.7f, patches(x, z, 14, 9)));
          }
          // The wheels throw the stones out, so they lie along the edge.
          if (number(i, k, 10) < fade * (0.01f + 0.40f * std::exp(-off / 2.5f))) {
            const float size = 0.014f + 0.045f * std::pow(number(i, k, 11), 3.0f);
            const float sx = x + 0.2f * (a - 0.5f), sz = z + 0.2f * (b - 0.5f);
            const Basis shape = Basis(Vector3(0, 1, 0), turn) *
                                Basis::from_scale(Vector3(1, 0.55f + 0.3f * a, 0.65f + 0.35f * b) * size);
            append(stones, Transform3D(shape, Vector3(sx, ground(sx, sz) + 0.25f * size, sz) - origin), a, b, 0);
          }
        }
      }
      if (tufts.is_empty() && stones.is_empty()) continue;
      Dictionary chunk;
      chunk["origin"] = origin;
      chunk["tufts"] = tufts;
      chunk["stones"] = stones;
      chunks.push_back(chunk);
    }
  }

  TypedArray<Transform3D> stakes;
  const auto stake = [&](float x, float z) {
    if (area.outside(x, z) < 0.5f * kStakeOff) return;
    const int n = static_cast<int>(stakes.size());
    const Basis turned = Basis(Vector3(1, 0, 0), 0.14f * (number(n, 0, 12) - 0.5f)) * Basis(Vector3(0, 0, 1), 0.14f * (number(n, 0, 13) - 0.5f));
    stakes.push_back(Transform3D(turned, Vector3(x, ground(x, z), z)));
  };
  const float end = area.half_straight + area.turn;
  for (float z = -end; z <= end; z += kStakes) {
    for (const float s : {-1.0f, 1.0f}) stake(s * (area.half_way(z) + kStakeOff), z);
  }
  for (const float s : {-1.0f, 1.0f}) {
    for (const float edge : {area.turn - area.half_lane - kStakeOff, area.turn + area.half_lane + kStakeOff}) {
      for (float z = -area.half_straight; z <= area.half_straight; z += kStakes) stake(s * edge, z);
      const int count = static_cast<int>(static_cast<float>(M_PI) * edge / kStakes);
      for (int i = 1; i < count; ++i) {
        const float angle = static_cast<float>(M_PI) * static_cast<float>(i) / static_cast<float>(count);
        stake(edge * std::cos(angle), s * (area.half_straight + edge * std::sin(angle)));
      }
    }
  }
  out["chunks"] = chunks;
  out["stakes"] = stakes;
  return out;
}

void DtRoadside::_bind_methods() {
  ClassDB::bind_static_method("DtRoadside", D_METHOD("scatter", "host", "area"), &DtRoadside::scatter);
  ClassDB::bind_static_method("DtRoadside", D_METHOD("outside", "area", "x", "z"), &DtRoadside::outside);
}
