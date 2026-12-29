#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "dt/dt_api.h"
#include "sim/simulation.h"

namespace dt {

// Brings the ground from the simulation to the host as height tiles in rings around the viewer.
//
// A tile of level `lod` is delivered when it reaches into the ring from kRadius[lod - 1] to kRadius[lod], so the
// finest tiles form a disc and every coarser level a ring around it. A delivered tile comes again when it changes.
// Beyond kForget times its radius it is forgotten and comes again once the viewer has returned.
// A changed tile of the last level also comes beyond its ring, so that a host can keep a map of the distance: the
// viewer may be put away while the finer rings still cover the change.
class GroundView {
 public:
  static constexpr int kLevels = 4;
  static constexpr float kRadius[kLevels] = {15, 30, 60, 120};  // m
  static constexpr float kMargin = 3;  // m by which the rings are wider, so that tiles arrive before they are needed
  static constexpr float kForget = 1.5f;
  static constexpr int kSamples = 33;

  // Sends everything again. Only while the simulation stands still.
  void restart(const Simulation& simulation);

  // Between ticks, by the thread that runs them. Copies what has changed around the viewer.
  void follow(const Simulation& simulation, bool everything_now);

  // By the host thread. Nothing is copied before the first call of look_from.
  void look_from(const Vec3& viewer);
  int take(dt_tile* out, int max);

 private:
  static constexpr int kSide = SoilField::kTileCells;
  static constexpr int kArea = kSide * kSide;
  using Heights = std::array<float, kArea>;
  using Surface = std::array<uint8_t, 4>;

  struct Key {
    int x, z;
    bool operator==(const Key&) const = default;
  };
  struct TileKey {
    int lod, x, z;
    bool operator==(const TileKey&) const = default;
  };
  struct KeyHash {
    size_t operator()(const Key& k) const {
      const uint64_t both = uint64_t{static_cast<uint32_t>(k.x)} << 32 | static_cast<uint32_t>(k.z);
      return static_cast<size_t>((both * 0x9e3779b97f4a7c15ULL) >> 20);
    }
    size_t operator()(const TileKey& k) const { return (*this)(Key{k.x * kLevels + k.lod, k.z}); }
  };

  // One tile of the soil field at all levels; never changed once it is shared.
  struct Patch {
    std::shared_ptr<const Heights> untouched;
    Heights height;
    std::array<Surface, kArea> surface;
    // Means over blocks of 2, 4 and 8 cells, one level after the other. The height is relative to the untouched
    // ground, so that a coarse sample fits its untouched neighbours.
    static constexpr int kCoarse = kArea / 4 + kArea / 16 + kArea / 64;
    std::array<float, kCoarse> change;
    std::array<Surface, kCoarse> coarse;
  };
  using PatchPtr = std::shared_ptr<const Patch>;

  struct News {
    PatchPtr patch;         // null when only the end of the patch is news
    bool given_up = false;  // too far away to be kept up to date
  };
  struct Known {
    bool shared = false;
    std::shared_ptr<const Heights> untouched;
  };
  struct Buffer {
    float height[kSamples * kSamples];
    uint8_t surface[kSamples * kSamples * 4];
  };

  Surface surface_of(float loose, float density, float moisture, float water, uint8_t material, float dug) const;
  Surface untouched_surface(float x, float z) const;
  PatchPtr make_patch(Key key, const Cell* cells, Known& known) const;
  void share(Key key, PatchPtr patch);
  void give_up(Key key);
  // Calls f for every tile of a level that shows the patch, until it returns true. Returns whether it did.
  template <class F>
  static bool any_tile_with(Key key, int lod, F&& f);
  void mark_changed(Key key);
  bool complete(const TileKey& key) const;
  void drop_given_up();
  void build(const TileKey& key, Buffer& buffer) const;

  // Read by both threads, changed only by restart.
  std::shared_ptr<const World> world_;
  std::array<float, 256> density_{};

  // Simulation thread.
  uint32_t seen_ = 0;
  std::unordered_map<Key, Known, KeyHash> known_;
  Vec3 scanned_from_;
  bool scan_again_ = true;

  std::mutex mutex_;
  std::optional<Vec3> shared_viewer_;
  std::unordered_map<Key, News, KeyHash> news_;

  // Host thread.
  Vec3 viewer_, purged_from_;
  uint32_t version_ = 0;
  std::unordered_map<Key, PatchPtr, KeyHash> patches_;   // null: changed, but too far away to be known
  std::unordered_set<Key, KeyHash> given_up_;            // kept in patches_ for tiles that wait to be sent
  std::unordered_map<TileKey, bool, KeyHash> sent_;  // true when it has changed since
  std::vector<std::unique_ptr<Buffer>> buffers_;
};

}  // namespace dt
