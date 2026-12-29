#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "base/tuning.h"
#include "base/vec.h"
#include "soil/materials.h"
#include "soil/relax.h"
#include "soil/worker_pool.h"

namespace dt {

struct Cell {
  float base;      // height of the firm ground under the loose layer
  float loose;     // thickness of the loose layer; the surface is base + loose
  float moisture;  // share of the dry mass
  float density;   // dry, kg/m3; rises when compacted
  float vx, vz;    // set by contacts that push the soil; relax carries the soil along and slows it down
  float water;     // depth of standing water above the surface
  uint8_t material;
};

// The untouched ground. Called from several threads at once and must always return the same values.
struct TerrainSource {
  virtual ~TerrainSource() = default;
  virtual float height(float, float) const { return 0; }  // top of the loose layer
  virtual uint8_t material(float, float) const { return 0; }
  virtual float loose_depth(float, float) const { return 0; }
  virtual float moisture(float, float) const { return 0; }
};

struct ChangedTile {
  int tx, tz;
  uint32_t version;
  const Cell* cells;  // kTileCells * kTileCells, row by row along x; valid only during the call
};

// Loose soil on an unlimited ground. Cell (cx, cz) is centred on (cx, cz) * kCellSize and only tiles that
// differ from the TerrainSource are kept. Only relax uses other threads; all calls must come from one
// thread at a time.
class SoilField {
 public:
  static constexpr float kCellSize = 0.05f;
  static constexpr int kTileCells = kTileSide;

  static int cell_index(float metres) { return static_cast<int>(std::floor(metres / kCellSize + 0.5f)); }

  // Both references must outlive the field. Changed materials take effect at the next relax.
  SoilField(const Materials& materials, const TerrainSource& source, Tuning& tuning);
  ~SoilField();

  // The cell may be changed until the next relax. First applies flow the tile missed while asleep, as much as fits
  // into one call; the following updates do the rest.
  Cell& wake(int cx, int cz) {
    const int slot = find(cx >> kTileBits, cz >> kTileBits);
    Live* live = slot >= 0 ? tiles_[static_cast<size_t>(slot)].live.get() : nullptr;
    if (!live || live->owed > kOverdue) live = &rouse_now(cx >> kTileBits, cz >> kTileBits);
    live->touched = true;
    return live->cells[padded_index(cx & kTileMask, cz & kTileMask)];
  }
  Cell peek(int cx, int cz) const {
    const int slot = find(cx >> kTileBits, cz >> kTileBits);
    if (slot >= 0) {
      if (const Live* live = tiles_[static_cast<size_t>(slot)].live.get()) {
        return live->cells[padded_index(cx & kTileMask, cz & kTileMask)];
      }
    }
    return peek_asleep(slot, cx, cz);
  }
  // The same for all tiles within `reach` metres. Do this before copying cells that will be written back:
  // waking them afterwards would move the soil under the copy.
  void catch_up(float x, float z, float reach);
  // Interpolated surface without water.
  float height(float x, float z) const;

  // One update of slumping and flow. Tiles far from the focus run at a quarter of the rate.
  void relax(double dt, Vec3 focus);

  // Returns the mass really taken.
  double remove(int cx, int cz, double kg);
  // Spreads the soil over a small mound at the material's natural density.
  void deposit(float x, float z, double kg, uint8_t material, float moisture);

  // Loose soil in all kept tiles, and what the same tiles held before they were touched. Their
  // difference is the net mass added; either one alone grows as new tiles are touched.
  double total_mass() const;
  double original_mass() const;

  // Calls f(const ChangedTile&) for tiles changed after version `since`. Changes appear with the relax
  // that follows them; settling slower than half a millimetre is reported in steps of that size.
  uint32_t version() const { return version_; }
  template <class F>
  void for_each_changed(uint32_t since, F&& f) const {
    std::unique_ptr<Cell[]> cells;
    for (size_t slot = 0; slot < versions_.size(); ++slot) {
      if (versions_[slot] <= since) continue;
      if (!cells) cells = std::make_unique_for_overwrite<Cell[]>(kTileCells * kTileCells);
      read_tile(static_cast<int>(slot), cells.get());
      f(ChangedTile{tiles_[slot].tx, tiles_[slot].tz, versions_[slot], cells.get()});
    }
  }

  size_t stored_bytes() const { return stored_bytes_; }
  int awake_tiles() const { return static_cast<int>(live_.size()); }
  bool is_awake(int cx, int cz) const {
    const int slot = find(cx >> kTileBits, cz >> kTileBits);
    return slot >= 0 && tiles_[static_cast<size_t>(slot)].live;
  }

  // Does not change results.
  void set_thread_count(int threads) { pool_.set_thread_count(threads); }

 private:
  static constexpr int kTileBits = 5;
  static constexpr int kTileMask = kTileCells - 1;
  static_assert(1 << kTileBits == kTileCells);
  static constexpr float kOverdue = 0.5f;

  struct Live {
    Cell cells[kPadded * kPadded];
    float hold[kPadded * kPadded], ground[kPadded * kPadded];
    float owed = 0;  // s, time that has passed but was not simulated yet
    float late = 0;  // s, the same, but left to the next updates
    float step = 0;
    float quiet = 0;
    float unreported = 0;  // m
    bool touched = false, active = false, blocked = false;
    FlowResult result;
  };

  // Blocks of 2^level cells that differ from the original ground.
  struct Packed {
    std::unique_ptr<std::byte[]> data;
    uint32_t bytes = 0;
    uint16_t records = 0;
    uint8_t level = 0;
    bool has_base = false;  // also stores base and water
  };

  struct Tile {
    int tx = 0, tz = 0;
    std::unique_ptr<Live> live;
    Packed packed;
    double original_mass = 0;
    double mass = 0;  // valid while asleep
    double slept_at = 0;
    bool unsettled = false, listed = false;
  };

  struct Entry {
    int tx, tz, slot;
  };

  static size_t hash(int tx, int tz) {
    const uint64_t key = static_cast<uint64_t>(static_cast<uint32_t>(tx)) << 32 | static_cast<uint32_t>(tz);
    return static_cast<size_t>((key * 0x9e3779b97f4a7c15ULL) >> 32);
  }
  int find(int tx, int tz) const {
    for (size_t i = hash(tx, tz) & index_mask_;; i = (i + 1) & index_mask_) {
      const Entry& e = index_[i];
      if (e.slot < 0 || (e.tx == tx && e.tz == tz)) return e.slot;
    }
  }
  void index_insert(int tx, int tz, int slot);
  void index_erase(int tx, int tz);

  Tile& tile(int slot) { return tiles_[static_cast<size_t>(slot)]; }
  const Tile& tile(int slot) const { return tiles_[static_cast<size_t>(slot)]; }

  Cell original(int cx, int cz) const;
  Cell peek_asleep(int slot, int cx, int cz) const;
  void read_tile(int slot, Cell* out) const;
  static void unpack(const Packed& packed, Cell* cells);
  void pack(Tile& t, const Cell* cells, const Cell* originals, int level) const;

  int rouse(int tx, int tz);
  Live& rouse_now(int tx, int tz);
  void update_borders_around(int slot);
  void put_to_sleep(const std::vector<int>& slots, bool settled);
  void flow(const std::vector<int>& slots);
  void absorb(int slot);
  void wake_where_spilling(int slot);
  void revive_unsettled(const Vec3& focus);
  void trim_awake(const Vec3& focus);
  void limit_memory();
  double distance_squared(const Tile& t, const Vec3& focus) const;
  void refresh_table();

  const Materials& materials_;
  const TerrainSource& source_;
  float original_density_[256];
  const float *slump_rate_, *flow_depth_, *rest_stiffening_, *bank_height_, *near_radius_, *max_awake_, *memory_mb_;
  FlowTable table_;
  WorkerPool pool_;

  std::vector<Entry> index_;
  size_t index_mask_ = 0, index_used_ = 0;
  std::vector<Tile> tiles_;
  std::vector<uint32_t> versions_;  // by slot, 0 = never changed
  std::vector<int> free_slots_, live_, unsettled_;
  struct Candidate {
    int slot;
    double slept_at;
    uint8_t level;
  };
  std::vector<Candidate> simplify_queue_;
  size_t simplify_next_ = 0;

  size_t stored_bytes_ = 0;
  double time_ = 0;
  uint32_t version_ = 0;
  uint64_t updates_ = 0;
};

}  // namespace dt
