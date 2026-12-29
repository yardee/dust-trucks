#pragma once

#include <bit>
#include <cstdint>
#include <string_view>

#include "base/vec.h"

namespace dt {

struct Hasher {
  uint64_t value = 0xcbf29ce484222325ULL;

  void add(uint64_t v) {
    value = (value ^ v) * 0x9fb21c651e98df25ULL;
    value ^= value >> 29;
  }
  void add(double v) { add(std::bit_cast<uint64_t>(v)); }
  void add(float v) { add(uint64_t{std::bit_cast<uint32_t>(v)}); }
  void add(float a, float b) { add(uint64_t{std::bit_cast<uint32_t>(a)} << 32 | std::bit_cast<uint32_t>(b)); }
  void add(const Vec3& v) {
    add(v.x);
    add(v.y);
    add(v.z);
  }
  void add(const Quat& q) {
    add(q.x);
    add(q.y);
    add(q.z);
    add(q.w);
  }
  void add(std::string_view text) {
    for (const char c : text) add(uint64_t{static_cast<unsigned char>(c)});
    add(uint64_t{text.size()});
  }
};

}  // namespace dt
