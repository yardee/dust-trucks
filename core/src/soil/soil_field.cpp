#include "soil/soil_field.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <tuple>

namespace dt {

namespace {

constexpr int kSide = SoilField::kTileCells;
constexpr int kTileArea = kSide * kSide;
constexpr float kDx = SoilField::kCellSize;
constexpr double kCellArea = static_cast<double>(kDx) * kDx;
constexpr float kQuietBeforeSleep = 0.5f;
constexpr float kReportedChange = 5e-4f;
constexpr int kFarInterval = 4;
constexpr size_t kMaxPacksPerUpdate = 32;
constexpr int kMaxRevivalsPerUpdate = 8;
constexpr double kReviveRadius = 60;
constexpr int kCoarsestLevel = 3;
constexpr float kLongestCatchUp = 1800;
constexpr int kMostStepsPerCall = 16;

double mass_of(const Cell& c) { return static_cast<double>(c.loose) * c.density * kCellArea; }

bool same_bits(float a, float b) { return std::bit_cast<uint32_t>(a) == std::bit_cast<uint32_t>(b); }

int mask_words(int level) { return std::max(1, (kTileArea >> (2 * level)) / 64); }

struct Neighbour {
  int dx, dz;
};
constexpr Neighbour kNeighbours[] = {{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}};

// Copies the cells of the neighbour at (dx, dz) that touch the tile into the tile's border.
void copy_border(const Cell* neighbour, Cell* cells, int dx, int dz) {
  const int x0 = dx < 0 ? -1 : (dx > 0 ? kSide : 0), x1 = dx == 0 ? kSide : x0 + 1;
  const int z0 = dz < 0 ? -1 : (dz > 0 ? kSide : 0), z1 = dz == 0 ? kSide : z0 + 1;
  for (int z = z0; z < z1; ++z) {
    std::copy_n(neighbour + padded_index(x0 - dx * kSide, z - dz * kSide), x1 - x0, cells + padded_index(x0, z));
  }
}

// Arrays inside the packed block, in this order: mask, loose, density, moisture, [base, water], material.
struct PackedView {
  uint64_t* mask;
  float *loose, *density, *moisture, *base, *water;
  uint8_t* material;

  PackedView(std::byte* data, int level, int records, bool has_base) {
    mask = reinterpret_cast<uint64_t*>(data);
    loose = reinterpret_cast<float*>(mask + mask_words(level));
    density = loose + records;
    moisture = density + records;
    base = has_base ? moisture + records : nullptr;
    water = has_base ? base + records : nullptr;
    material = reinterpret_cast<uint8_t*>(moisture + records * (has_base ? 3 : 1));
  }
  static size_t bytes(int level, int records, bool has_base) {
    return static_cast<size_t>(mask_words(level)) * 8 + static_cast<size_t>(records) * ((has_base ? 5 : 3) * 4 + 1);
  }
  // Coarse blocks keep the detail of the original base and shift it.
  void apply(int record, int level, Cell& c) const {
    c.loose = loose[record];
    c.density = density[record];
    c.moisture = moisture[record];
    c.material = material[record];
    if (base) {
      c.base = level == 0 ? base[record] : c.base + base[record];
      c.water = level == 0 ? water[record] : c.water + water[record];
    }
  }
};

}  // namespace

SoilField::SoilField(const Materials& materials, const TerrainSource& source, Tuning& tuning)
    : materials_(materials),
      source_(source),
      slump_rate_(tuning.add("soil.slump_rate", "soil", 0.03f, 0.001f, 0.1f)),
      flow_depth_(tuning.add("soil.flow_depth", "soil", 0.06f, 0.02f, 0.3f)),
      rest_stiffening_(tuning.add("soil.rest_stiffening", "soil", 50, 1, 1000)),
      bank_height_(tuning.add("soil.bank_height", "soil", 0.2f, 0, 1)),
      near_radius_(tuning.add("soil.near_radius", "soil", 12, 3, 60)),
      max_awake_(tuning.add("soil.max_awake_tiles", "soil", 600, 32, 2000)),
      memory_mb_(tuning.add("soil.memory_mb", "soil", 2048, 32, 2048)),
      table_(materials, {*slump_rate_, *flow_depth_, *rest_stiffening_, *bank_height_}),
      pool_(std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 4, 1, 6)),
      index_(64, Entry{0, 0, -1}),
      index_mask_(63) {
  for (int id = 0; id < 256; ++id) original_density_[id] = materials[std::min(id, materials.size() - 1)].density;
}

SoilField::~SoilField() = default;

void SoilField::index_insert(int tx, int tz, int slot) {
  if ((index_used_ + 1) * 2 > index_.size()) {
    std::vector<Entry> old(index_.size() * 2, Entry{0, 0, -1});
    old.swap(index_);
    index_mask_ = index_.size() - 1;
    index_used_ = 0;
    for (const Entry& e : old) {
      if (e.slot >= 0) index_insert(e.tx, e.tz, e.slot);
    }
  }
  size_t i = hash(tx, tz) & index_mask_;
  while (index_[i].slot >= 0) i = (i + 1) & index_mask_;
  index_[i] = {tx, tz, slot};
  ++index_used_;
}

void SoilField::index_erase(int tx, int tz) {
  size_t hole = hash(tx, tz) & index_mask_;
  while (index_[hole].tx != tx || index_[hole].tz != tz || index_[hole].slot < 0) hole = (hole + 1) & index_mask_;
  // Move later entries of the same probe chain back so that no lookup stops early at the hole.
  for (size_t i = (hole + 1) & index_mask_; index_[i].slot >= 0; i = (i + 1) & index_mask_) {
    const size_t home = hash(index_[i].tx, index_[i].tz) & index_mask_;
    if (((i - home) & index_mask_) >= ((i - hole) & index_mask_)) {
      index_[hole] = index_[i];
      hole = i;
    }
  }
  index_[hole].slot = -1;
  --index_used_;
}

Cell SoilField::original(int cx, int cz) const {
  const float x = static_cast<float>(cx) * kDx, z = static_cast<float>(cz) * kDx;
  Cell c{};
  c.loose = std::max(0.0f, source_.loose_depth(x, z));
  c.base = source_.height(x, z) - c.loose;
  c.moisture = source_.moisture(x, z);
  c.material = source_.material(x, z);
  c.density = original_density_[c.material];
  return c;
}

Cell SoilField::peek_asleep(int slot, int cx, int cz) const {
  Cell c = original(cx, cz);
  if (slot < 0) return c;
  const Packed& p = tile(slot).packed;
  if (p.records == 0) return c;
  const PackedView view(p.data.get(), p.level, p.records, p.has_base);
  const int block = ((cz & kTileMask) >> p.level) * (kSide >> p.level) + ((cx & kTileMask) >> p.level);
  const int word = block / 64;
  const uint64_t bit = 1ULL << (block % 64);
  if (!(view.mask[word] & bit)) return c;
  int record = std::popcount(view.mask[word] & (bit - 1));
  for (int i = 0; i < word; ++i) record += std::popcount(view.mask[i]);
  view.apply(record, p.level, c);
  return c;
}

// `cells` holds the original tile, kTileArea cells.
void SoilField::unpack(const Packed& p, Cell* cells) {
  if (p.records == 0) return;
  const PackedView view(p.data.get(), p.level, p.records, p.has_base);
  const int size = 1 << p.level, blocks = kSide >> p.level;
  int record = 0;
  for (int block = 0; block < blocks * blocks; ++block) {
    if (!(view.mask[block / 64] >> (block % 64) & 1)) continue;
    Cell* corner = cells + (block / blocks * kSide + block % blocks) * size;
    for (int z = 0; z < size; ++z) {
      for (int x = 0; x < size; ++x) view.apply(record, p.level, corner[z * kSide + x]);
    }
    ++record;
  }
}

void SoilField::read_tile(int slot, Cell* out) const {
  const Tile& t = tile(slot);
  if (t.live) {
    for (int z = 0; z < kSide; ++z) std::copy_n(t.live->cells + padded_index(0, z), kSide, out + z * kSide);
    return;
  }
  for (int i = 0; i < kTileArea; ++i) out[i] = original(t.tx * kSide + i % kSide, t.tz * kSide + i / kSide);
  unpack(t.packed, out);
}

void SoilField::pack(Tile& t, const Cell* cells, const Cell* originals, int level) const {
  const int size = 1 << level, blocks = kSide >> level;
  uint64_t mask[kTileArea / 64] = {};
  int records = 0;
  bool has_base = false;
  for (int block = 0; block < blocks * blocks; ++block) {
    const int corner = (block / blocks * kSide + block % blocks) * size;
    bool differs = false;
    for (int z = 0; z < size; ++z) {
      for (int x = 0; x < size; ++x) {
        const Cell& c = cells[corner + z * kSide + x];
        const Cell& o = originals[corner + z * kSide + x];
        const bool moved = !same_bits(c.base, o.base) || !same_bits(c.water, o.water);
        has_base |= moved;
        differs |= moved || !same_bits(c.loose, o.loose) || !same_bits(c.density, o.density) ||
                   !same_bits(c.moisture, o.moisture) || c.material != o.material;
      }
    }
    if (!differs) continue;
    mask[block / 64] |= 1ULL << (block % 64);
    ++records;
  }

  Packed& p = t.packed;
  p.level = static_cast<uint8_t>(level);
  p.records = static_cast<uint16_t>(records);
  p.has_base = has_base;
  p.bytes = records ? static_cast<uint32_t>(PackedView::bytes(level, records, has_base)) : 0;
  p.data = records ? std::make_unique_for_overwrite<std::byte[]>(p.bytes) : nullptr;
  if (records) {
    const PackedView view(p.data.get(), level, records, has_base);
    std::copy_n(mask, mask_words(level), view.mask);
    int record = 0;
    for (int block = 0; block < blocks * blocks; ++block) {
      if (!(mask[block / 64] >> (block % 64) & 1)) continue;
      const int corner = (block / blocks * kSide + block % blocks) * size;
      if (level == 0) {
        const Cell& c = cells[corner];
        view.loose[record] = c.loose;
        view.density[record] = c.density;
        view.moisture[record] = c.moisture;
        view.material[record] = c.material;
        if (has_base) {
          view.base[record] = c.base;
          view.water[record] = c.water;
        }
      } else {
        double loose = 0, mass = 0, wet = 0, moisture = 0, density = 0, base = 0, water = 0;
        double by_material[256] = {};
        uint8_t material = cells[corner].material;
        for (int z = 0; z < size; ++z) {
          for (int x = 0; x < size; ++x) {
            const int i = corner + z * kSide + x;
            const Cell& c = cells[i];
            const double m = static_cast<double>(c.loose) * c.density;
            loose += c.loose;
            mass += m;
            wet += m * c.moisture;
            density += c.density;
            moisture += c.moisture;
            base += c.base - originals[i].base;
            water += c.water - originals[i].water;
            by_material[c.material] += m;
            if (by_material[c.material] > by_material[material]) material = c.material;
          }
        }
        const double count = size * size;
        view.density[record] = static_cast<float>(loose > 0 ? mass / loose : density / count);
        view.loose[record] = static_cast<float>(mass / view.density[record] / count);
        view.moisture[record] = static_cast<float>(mass > 0 ? wet / mass : moisture / count);
        view.material[record] = material;
        if (has_base) {
          view.base[record] = static_cast<float>(base / count);
          view.water[record] = static_cast<float>(water / count);
        }
      }
      ++record;
    }
  }
  Cell packed_cells[kTileArea];
  if (level > 0) {
    std::copy_n(originals, kTileArea, packed_cells);
    unpack(p, packed_cells);
    cells = packed_cells;
  }
  t.mass = 0;
  for (int i = 0; i < kTileArea; ++i) t.mass += mass_of(cells[i]);
}

float SoilField::height(float x, float z) const {
  const float u = x / kDx, v = z / kDx;
  const float fu = std::floor(u), fv = std::floor(v);
  const int cx = static_cast<int>(fu), cz = static_cast<int>(fv);
  const auto surface = [](const Cell& c) { return c.base + c.loose; };
  float h00, h10, h01, h11;
  const int slot = find(cx >> kTileBits, cz >> kTileBits);
  const Live* live = slot >= 0 ? tile(slot).live.get() : nullptr;
  if (live && (cx & kTileMask) != kTileMask && (cz & kTileMask) != kTileMask) {
    const Cell* c = live->cells + padded_index(cx & kTileMask, cz & kTileMask);
    h00 = surface(c[0]);
    h10 = surface(c[1]);
    h01 = surface(c[kPadded]);
    h11 = surface(c[kPadded + 1]);
  } else {
    h00 = surface(peek(cx, cz));
    h10 = surface(peek(cx + 1, cz));
    h01 = surface(peek(cx, cz + 1));
    h11 = surface(peek(cx + 1, cz + 1));
  }
  const float a = u - fu, b = v - fv;
  return (h00 + (h10 - h00) * a) * (1 - b) + (h01 + (h11 - h01) * a) * b;
}

int SoilField::rouse(int tx, int tz) {
  int slot = find(tx, tz);
  if (slot >= 0 && tile(slot).live) return slot;
  const bool fresh = slot < 0;
  if (fresh) {
    if (free_slots_.empty()) {
      slot = static_cast<int>(tiles_.size());
      tiles_.emplace_back();
      versions_.push_back(0);
    } else {
      slot = free_slots_.back();
      free_slots_.pop_back();
    }
    index_insert(tx, tz, slot);
    stored_bytes_ += sizeof(Tile);
  }
  Tile& t = tile(slot);
  t.tx = tx;
  t.tz = tz;
  auto live = std::make_unique<Live>();

  // The largest difference to a neighbour in both directions covers every slope relax can see here.
  constexpr int kWide = kPadded + 2;
  float surface[kWide * kWide];
  Cell ground[kTileArea];
  const int x0 = tx * kSide - 2, z0 = tz * kSide - 2;
  for (int z = 0; z < kWide; ++z) {
    for (int x = 0; x < kWide; ++x) {
      const Cell c = original(x0 + x, z0 + z);
      surface[z * kWide + x] = c.base + c.loose;
      const int ix = x - 2, iz = z - 2;
      if (ix >= 0 && ix < kSide && iz >= 0 && iz < kSide) ground[iz * kSide + ix] = c;
    }
  }
  constexpr float kRounding = 1e-4f;
  for (int z = 0; z < kPadded; ++z) {
    for (int x = 0; x < kPadded; ++x) {
      const float* h = surface + (z + 1) * kWide + x + 1;
      const float along_x = std::max(std::abs(h[0] - h[-1]), std::abs(h[1] - h[0]));
      const float along_z = std::max(std::abs(h[0] - h[-kWide]), std::abs(h[kWide] - h[0]));
      live->ground[z * kPadded + x] = h[0];
      live->hold[z * kPadded + x] = std::sqrt(along_x * along_x + along_z * along_z) + kRounding;
    }
  }

  if (fresh) {
    t.original_mass = 0;
    for (const Cell& c : ground) t.original_mass += mass_of(c);
  } else {
    unpack(t.packed, ground);
    if (t.unsettled) live->owed = static_cast<float>(std::min<double>(time_ - t.slept_at, kLongestCatchUp));
    stored_bytes_ -= t.packed.bytes;
    t.packed = {};
    t.unsettled = false;
  }
  for (int z = 0; z < kSide; ++z) std::copy_n(ground + z * kSide, kSide, live->cells + padded_index(0, z));
  for (const Neighbour& n : kNeighbours) {
    const int other = find(tx + n.dx, tz + n.dz);
    if (other >= 0 && tile(other).live) {
      copy_border(tile(other).live->cells, live->cells, n.dx, n.dz);
      continue;
    }
    for (int z = n.dz < 0 ? -1 : (n.dz > 0 ? kSide : 0), z1 = n.dz == 0 ? kSide : z + 1; z < z1; ++z) {
      for (int x = n.dx < 0 ? -1 : (n.dx > 0 ? kSide : 0), x1 = n.dx == 0 ? kSide : x + 1; x < x1; ++x) {
        live->cells[padded_index(x, z)] = peek_asleep(other, tx * kSide + x, tz * kSide + z);
      }
    }
  }
  t.live = std::move(live);
  live_.push_back(slot);
  stored_bytes_ += sizeof(Live);
  return slot;
}

SoilField::Live& SoilField::rouse_now(int tx, int tz) {
  const int slot = rouse(tx, tz);
  if (tile(slot).live->owed > kOverdue) {
    // Neighbours that also slept have to catch up together, their soil flows across the border.
    std::vector<int> group{slot};
    for (const Neighbour& n : kNeighbours) {
      const int other = find(tx + n.dx, tz + n.dz);
      if (other < 0 || !(tile(other).unsettled || (tile(other).live && tile(other).live->owed > kOverdue))) continue;
      group.push_back(rouse(tx + n.dx, tz + n.dz));
    }
    std::vector<int> running;
    for (int i = 0;; ++i) {
      running.clear();
      for (const int member : group) {
        Live& live = *tile(member).live;
        if (live.owed <= 0) continue;
        if (i == kMostStepsPerCall) {
          live.late += live.owed;
          live.owed = 0;
          continue;
        }
        live.step = std::min(live.owed, table_.max_step);
        live.owed -= live.step;
        running.push_back(member);
      }
      if (running.empty()) break;
      flow(running);
      for (const int member : running) {
        // Reported by the next relax, a reader may already have seen the current version.
        Live& live = *tile(member).live;
        live.unreported += live.result.height_change;
      }
    }
  }
  return *tile(slot).live;
}

void SoilField::catch_up(float x, float z, float reach) {
  const int tx1 = cell_index(x + reach) >> kTileBits, tz1 = cell_index(z + reach) >> kTileBits;
  for (int tz = cell_index(z - reach) >> kTileBits; tz <= tz1; ++tz) {
    for (int tx = cell_index(x - reach) >> kTileBits; tx <= tx1; ++tx) {
      const int slot = find(tx, tz);
      if (slot < 0) continue;
      const Tile& t = tile(slot);
      const double owed = t.live ? t.live->owed : (t.unsettled ? time_ - t.slept_at : 0);
      if (owed > kOverdue) rouse_now(tx, tz);
    }
  }
}

// Advances the given tiles by their step. Soil crosses a border only when both tiles take part.
void SoilField::flow(const std::vector<int>& slots) {
  for (const int slot : slots) tile(slot).live->active = true;
  pool_.run(static_cast<int>(slots.size()), 2, [&](int phase, int i) {
    Tile& t = tile(slots[static_cast<size_t>(i)]);
    Live& live = *t.live;
    const auto awake_neighbour = [&](const Neighbour& n) -> const Live* {
      const int other = find(t.tx + n.dx, t.tz + n.dz);
      return other >= 0 ? tile(other).live.get() : nullptr;
    };
    if (phase == 0) {
      for (const Neighbour& n : kNeighbours) {
        if (const Live* other = awake_neighbour(n)) copy_border(other->cells, live.cells, n.dx, n.dz);
      }
      return;
    }
    float step[3][3] = {};
    uint8_t open = 0;
    step[1][1] = live.step;
    for (const Neighbour& n : kNeighbours) {
      const Live* other = awake_neighbour(n);
      if (!other || !other->active) continue;
      step[n.dz + 1][n.dx + 1] = other->step;
      if (n.dz == 0) open |= n.dx < 0 ? kWest : kEast;
      if (n.dx == 0) open |= n.dz < 0 ? kNorth : kSouth;
    }
    live.result = flow_tile(live.cells, live.hold, live.ground, step, open, table_);
  });
  for (const int slot : slots) tile(slot).live->active = false;
}

void SoilField::absorb(int slot) {
  Live& live = *tile(slot).live;
  const FlowResult& r = live.result;
  live.unreported += r.height_change;
  if (live.touched || live.unreported > kReportedChange) {
    versions_[static_cast<size_t>(slot)] = version_;
    live.unreported = 0;
  }
  const bool calm = !live.touched && !r.moving && r.slope_excess < kSettledSlope;
  live.quiet = calm ? live.quiet + live.step : 0;
}

void SoilField::wake_where_spilling(int slot) {
  Live& live = *tile(slot).live;
  live.blocked = false;
  const uint8_t spills = live.result.spills;
  if (!spills) return;
  const int tx = tile(slot).tx, tz = tile(slot).tz;
  constexpr std::pair<Side, Neighbour> kSides[] = {{kWest, {-1, 0}}, {kEast, {1, 0}}, {kNorth, {0, -1}}, {kSouth, {0, 1}}};
  for (const auto& [side, n] : kSides) {
    if (!(spills & side) || is_awake((tx + n.dx) * kSide, (tz + n.dz) * kSide)) continue;
    if (awake_tiles() < static_cast<int>(*max_awake_)) rouse(tx + n.dx, tz + n.dz);
    else live.blocked = true;
  }
}

void SoilField::update_borders_around(int slot) {
  const Tile& t = tile(slot);
  for (const Neighbour& n : kNeighbours) {
    const int other = find(t.tx + n.dx, t.tz + n.dz);
    if (other >= 0 && tile(other).live) copy_border(t.live->cells, tile(other).live->cells, -n.dx, -n.dz);
  }
}

void SoilField::put_to_sleep(const std::vector<int>& slots, bool settled) {
  if (slots.empty()) return;
  for (const int slot : slots) {
    Tile& t = tile(slot);
    for (Cell& c : t.live->cells) c.vx = c.vz = 0;
    update_borders_around(slot);
    t.unsettled = !settled || t.live->blocked;
    t.slept_at = settled ? time_ : time_ - t.live->owed - t.live->late;
    if (t.unsettled && !t.listed) {
      t.listed = true;
      unsettled_.push_back(slot);
    }
    if (t.live->unreported > 0) versions_[static_cast<size_t>(slot)] = version_;
  }
  pool_.run(static_cast<int>(slots.size()), 1, [&](int, int i) {
    Tile& t = tile(slots[static_cast<size_t>(i)]);
    Cell cells[kTileArea], ground[kTileArea];
    for (int z = 0; z < kSide; ++z) std::copy_n(t.live->cells + padded_index(0, z), kSide, cells + z * kSide);
    for (int k = 0; k < kTileArea; ++k) ground[k] = original(t.tx * kSide + k % kSide, t.tz * kSide + k / kSide);
    pack(t, cells, ground, 0);
  });
  for (const int slot : slots) {
    Tile& t = tile(slot);
    t.live.reset();
    stored_bytes_ += t.packed.bytes;
    stored_bytes_ -= sizeof(Live);
    if (t.packed.records == 0 && !t.unsettled) {
      index_erase(t.tx, t.tz);
      versions_[static_cast<size_t>(slot)] = 0;
      free_slots_.push_back(slot);
      stored_bytes_ -= sizeof(Tile);
    }
  }
  std::erase_if(live_, [&](int slot) { return !tile(slot).live; });
}

double SoilField::distance_squared(const Tile& t, const Vec3& focus) const {
  const double size = static_cast<double>(kSide) * kDx;
  const double dx = (t.tx + 0.5) * size - focus.x, dz = (t.tz + 0.5) * size - focus.z;
  return dx * dx + dz * dz;
}

void SoilField::revive_unsettled(const Vec3& focus) {
  if (unsettled_.empty()) return;
  std::erase_if(unsettled_, [&](int slot) {
    if (tile(slot).unsettled) return false;
    tile(slot).listed = false;
    return true;
  });
  const int limit = static_cast<int>(*max_awake_);
  double farthest_awake = 0;
  if (awake_tiles() >= limit) {
    for (const int slot : live_) farthest_awake = std::max(farthest_awake, distance_squared(tile(slot), focus));
  }
  using Choice = std::tuple<double, int, int>;
  std::vector<Choice> choices;
  for (const int slot : unsettled_) {
    const Tile& t = tile(slot);
    const double distance = distance_squared(t, focus);
    const bool room = awake_tiles() < limit ? distance < kReviveRadius * kReviveRadius || awake_tiles() * 2 < limit
                                            : distance < 0.6 * farthest_awake;
    if (room) choices.push_back({distance, t.tz, t.tx});
  }
  const size_t count = std::min<size_t>(choices.size(), kMaxRevivalsPerUpdate);
  std::partial_sort(choices.begin(), choices.begin() + static_cast<std::ptrdiff_t>(count), choices.end());
  for (size_t i = 0; i < count; ++i) rouse(std::get<2>(choices[i]), std::get<1>(choices[i]));
}

void SoilField::trim_awake(const Vec3& focus) {
  const int excess = awake_tiles() - static_cast<int>(*max_awake_);
  if (excess <= 0) return;
  using Choice = std::tuple<double, int, int, int>;
  std::vector<Choice> choices;
  for (const int slot : live_) {
    const Tile& t = tile(slot);
    if (!t.live->touched) choices.push_back({-distance_squared(t, focus), t.tz, t.tx, slot});
  }
  std::sort(choices.begin(), choices.end());
  std::vector<int> slots;
  for (size_t i = 0; i < choices.size() && i < static_cast<size_t>(excess); ++i) slots.push_back(std::get<3>(choices[i]));
  put_to_sleep(slots, false);
}

void SoilField::refresh_table() { table_ = FlowTable(materials_, {*slump_rate_, *flow_depth_, *rest_stiffening_, *bank_height_}); }

void SoilField::relax(double dt, Vec3 focus) {
  if (!(dt > 0)) return;
  time_ += dt;
  ++version_;
  ++updates_;
  refresh_table();
  revive_unsettled(focus);
  trim_awake(focus);

  const double near = static_cast<double>(*near_radius_) * *near_radius_;
  std::vector<int> running;
  running.reserve(live_.size());
  for (const int slot : live_) {
    Live& live = *tile(slot).live;
    live.owed += static_cast<float>(dt);
    const bool due = updates_ % kFarInterval == 0 || live.touched || distance_squared(tile(slot), focus) < near;
    if (!due) continue;
    live.step = std::min(live.owed, std::max(static_cast<float>(dt), table_.max_step));
    live.owed -= live.step;
    const float caught_up = std::clamp(table_.max_step - live.step, 0.0f, live.late);
    live.step += caught_up;
    live.late -= caught_up;
    running.push_back(slot);
  }
  flow(running);

  for (const int slot : running) {
    absorb(slot);
    tile(slot).live->touched = false;
  }
  for (const int slot : running) wake_where_spilling(slot);

  std::vector<int> settled;
  for (const int slot : running) {
    if (tile(slot).live->quiet >= kQuietBeforeSleep && settled.size() < kMaxPacksPerUpdate) settled.push_back(slot);
  }
  put_to_sleep(settled, true);
  limit_memory();
}

void SoilField::limit_memory() {
  const size_t limit = static_cast<size_t>(static_cast<double>(*memory_mb_) * 1024 * 1024);
  bool progress = true;
  while (stored_bytes_ > limit) {
    if (simplify_next_ == simplify_queue_.size()) {
      if (!progress) return;
      progress = false;
      simplify_queue_.clear();
      simplify_next_ = 0;
      for (size_t slot = 0; slot < tiles_.size(); ++slot) {
        const Tile& t = tiles_[slot];
        if (t.live || t.packed.records == 0 || t.packed.level >= kCoarsestLevel) continue;
        simplify_queue_.push_back({static_cast<int>(slot), t.slept_at, t.packed.level});
      }
      std::sort(simplify_queue_.begin(), simplify_queue_.end(), [](const Candidate& a, const Candidate& b) {
        return std::tie(a.level, a.slept_at, a.slot) < std::tie(b.level, b.slept_at, b.slot);
      });
      if (simplify_queue_.empty()) return;
    }
    const Candidate next = simplify_queue_[simplify_next_++];
    Tile& t = tile(next.slot);
    if (t.live || t.packed.records == 0 || t.slept_at != next.slept_at || t.packed.level != next.level) continue;
    bool bordering = false;
    for (const Neighbour& n : kNeighbours) bordering |= is_awake((t.tx + n.dx) * kSide, (t.tz + n.dz) * kSide);
    if (bordering) continue;
    Cell cells[kTileArea], ground[kTileArea];
    for (int k = 0; k < kTileArea; ++k) ground[k] = original(t.tx * kSide + k % kSide, t.tz * kSide + k / kSide);
    std::copy_n(ground, kTileArea, cells);
    unpack(t.packed, cells);
    stored_bytes_ -= t.packed.bytes;
    pack(t, cells, ground, next.level + 1);
    stored_bytes_ += t.packed.bytes;
    versions_[static_cast<size_t>(next.slot)] = version_;
    progress = true;
  }
}

double SoilField::remove(int cx, int cz, double kg) {
  if (!(kg > 0)) return 0;
  Cell& c = wake(cx, cz);
  const double before = mass_of(c);
  if (before <= 0) return 0;
  c.loose = static_cast<float>(c.loose * std::max(0.0, 1 - kg / before));
  return before - mass_of(c);
}

void SoilField::deposit(float x, float z, double kg, uint8_t material, float moisture) {
  if (!(kg > 0) || !std::isfinite(kg) || !std::isfinite(x) || !std::isfinite(z)) return;
  const float density = materials_[std::min<int>(material, materials_.size() - 1)].density;
  const double volume = kg / density;
  // Gives a mound of about 20 degrees, whatever its size.
  const double radius = std::clamp(1.2 * std::cbrt(volume) / kDx, 1.0, 40.0);
  const double u = x / static_cast<double>(kDx), v = z / static_cast<double>(kDx);
  const int x0 = static_cast<int>(std::ceil(u - radius)), x1 = static_cast<int>(std::floor(u + radius));
  const int z0 = static_cast<int>(std::ceil(v - radius)), z1 = static_cast<int>(std::floor(v + radius));
  const auto weight = [&](int cx, int cz) {
    return std::max(0.0, 1 - ((cx - u) * (cx - u) + (cz - v) * (cz - v)) / (radius * radius));
  };
  double sum = 0;
  for (int cz = z0; cz <= z1; ++cz) {
    for (int cx = x0; cx <= x1; ++cx) sum += weight(cx, cz);
  }
  for (int cz = z0; cz <= z1; ++cz) {
    for (int cx = x0; cx <= x1; ++cx) {
      const double w = weight(cx, cz);
      if (w <= 0) continue;
      const double added = kg * w / sum / kCellArea;
      Cell& c = wake(cx, cz);
      const double present = static_cast<double>(c.loose) * c.density;
      const double thickness = c.loose + added / density;
      c.loose = static_cast<float>(thickness);
      c.density = static_cast<float>((present + added) / thickness);
      c.moisture = static_cast<float>((present * c.moisture + added * moisture) / (present + added));
      if (added > present) c.material = material;
    }
  }
}

double SoilField::total_mass() const {
  double sum = 0;
  for (const Entry& e : index_) {
    if (e.slot < 0) continue;
    const Tile& t = tile(e.slot);
    if (!t.live) {
      sum += t.mass;
      continue;
    }
    for (int z = 0; z < kSide; ++z) {
      for (int x = 0; x < kSide; ++x) sum += mass_of(t.live->cells[padded_index(x, z)]);
    }
  }
  return sum;
}

double SoilField::original_mass() const {
  double sum = 0;
  for (const Entry& e : index_) {
    if (e.slot >= 0) sum += tile(e.slot).original_mass;
  }
  return sum;
}

}  // namespace dt
