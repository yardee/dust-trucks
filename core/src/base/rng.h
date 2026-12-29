#pragma once

#include <cstdint>

namespace dt {

// PCG32. The standard library's distributions may differ between toolchains, which would break replays.
struct Rng {
  explicit Rng(uint32_t seed) {
    next();
    state_ += seed;
    next();
  }

  uint32_t next() {
    const uint64_t old = state_;
    state_ = old * 6364136223846793005ULL + 1442695040888963407ULL;
    const uint32_t shifted = static_cast<uint32_t>(((old >> 18) ^ old) >> 27);
    const uint32_t rotation = static_cast<uint32_t>(old >> 59);
    return (shifted >> rotation) | (shifted << ((32 - rotation) & 31));
  }

  // 0 <= result < 1
  float unit() { return static_cast<float>(next() >> 8) * 0x1p-24f; }
  float range(float low, float high) { return low + (high - low) * unit(); }

 private:
  uint64_t state_ = 0;
};

}  // namespace dt
