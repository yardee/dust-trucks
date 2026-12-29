#include "sim/ground_view.h"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace dt {

namespace {

constexpr float kCell = SoilField::kCellSize;
constexpr double kPatchSize = static_cast<double>(kCell) * SoilField::kTileCells;
// Every patch that a delivered tile can touch lies within the first distance.
constexpr double kLoad = GroundView::kRadius[3] + 25, kDrop = kLoad + 30;
constexpr double kScanStep = 3;
constexpr int kMostLoads = 16;

// Physical values that fill a surface byte.
constexpr float kFullWetness = 0.35f;     // moisture
constexpr float kFullCompaction = 0.15f;  // share by which the density has risen
constexpr float kFirmLayer = 0.05f;       // m, a loose layer thinner than this lets the firm ground show through
constexpr float kFullRut = 0.2f;          // m below the untouched ground

uint8_t to_byte(float share) { return static_cast<uint8_t>(255 * std::clamp(share, 0.0f, 1.0f) + 0.5f); }

float coordinate(int cell) { return static_cast<float>(cell) * kCell; }

double nearest(const Vec3& viewer, double x, double z, double size) {
  const double dx = std::max({x - viewer.x, viewer.x - (x + size), 0.0});
  const double dz = std::max({z - viewer.z, viewer.z - (z + size), 0.0});
  return std::sqrt(dx * dx + dz * dz);
}

double farthest(const Vec3& viewer, double x, double z, double size) {
  const double dx = std::max(viewer.x - x, x + size - viewer.x), dz = std::max(viewer.z - z, z + size - viewer.z);
  return std::sqrt(dx * dx + dz * dz);
}

double ground_distance(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.z - b.z); }

// Start of a level in the arrays of coarse blocks.
constexpr int coarse_offset(int lod) { return lod == 1 ? 0 : (lod == 2 ? 256 : 320); }

}  // namespace

void GroundView::restart(const Simulation& simulation) {
  world_ = simulation.world();
  const Materials& materials = simulation.materials();
  for (int id = 0; id < 256; ++id) density_[static_cast<size_t>(id)] = materials[std::min(id, materials.size() - 1)].density;
  seen_ = 0;
  known_.clear();
  scan_again_ = true;
  const std::lock_guard lock(mutex_);
  news_.clear();
  patches_.clear();
  given_up_.clear();
  sent_.clear();
}

GroundView::Surface GroundView::surface_of(float loose, float density, float moisture, float water, uint8_t material,
                                           float dug) const {
  const float packed = (density / density_[material] - 1) / kFullCompaction;
  return {material, water > 0 ? uint8_t{255} : to_byte(moisture / kFullWetness),
          to_byte(std::max(packed, 1 - loose / kFirmLayer)), to_byte(dug / kFullRut)};
}

GroundView::Surface GroundView::untouched_surface(float x, float z) const {
  const uint8_t material = world_->material(x, z);
  return surface_of(world_->loose_depth(x, z), density_[material], world_->moisture(x, z), 0, material, 0);
}

GroundView::PatchPtr GroundView::make_patch(Key key, const Cell* cells, Known& known) const {
  if (!known.untouched) {
    auto heights = std::make_shared<Heights>();
    for (int i = 0; i < kArea; ++i) {
      (*heights)[static_cast<size_t>(i)] =
          world_->height(coordinate(key.x * kSide + i % kSide), coordinate(key.z * kSide + i / kSide));
    }
    known.untouched = std::move(heights);
  }
  auto patch = std::make_shared<Patch>();
  patch->untouched = known.untouched;
  const Heights& untouched = *known.untouched;
  for (size_t i = 0; i < kArea; ++i) {
    const Cell& c = cells[i];
    patch->height[i] = c.base + c.loose;
    patch->surface[i] = surface_of(c.loose, c.density, c.moisture, c.water, c.material, untouched[i] - patch->height[i]);
  }
  for (int lod = 1; lod < kLevels; ++lod) {
    const int side = kSide >> lod, finer = side * 2;
    for (int z = 0; z < side; ++z) {
      for (int x = 0; x < side; ++x) {
        float change = 0;
        int sum[4] = {}, deepest = 0;
        Surface first{};
        for (int k = 0; k < 4; ++k) {
          const size_t at = static_cast<size_t>((2 * z + k / 2) * finer + 2 * x + k % 2);
          const size_t from = at + static_cast<size_t>(lod > 1 ? coarse_offset(lod - 1) : 0);
          const Surface& s = lod == 1 ? patch->surface[at] : patch->coarse[from];
          change += lod == 1 ? patch->height[at] - untouched[at] : patch->change[from];
          if (k == 0) first = s;
          for (size_t b = 1; b < 3; ++b) sum[b] += s[b];
          // The mean would let a rut fade away with distance.
          deepest = std::max<int>(deepest, s[3]);
        }
        const size_t to = static_cast<size_t>(coarse_offset(lod) + z * side + x);
        patch->change[to] = change / 4;
        patch->coarse[to] = {first[0], static_cast<uint8_t>(sum[1] / 4), static_cast<uint8_t>(sum[2] / 4),
                             static_cast<uint8_t>(deepest)};
      }
    }
  }
  return patch;
}

void GroundView::share(Key key, PatchPtr patch) {
  const std::lock_guard lock(mutex_);
  news_[key] = {std::move(patch), false};
}

void GroundView::give_up(Key key) {
  const std::lock_guard lock(mutex_);
  news_[key].given_up = true;
}

void GroundView::follow(const Simulation& simulation, bool everything_now) {
  Vec3 viewer;
  {
    const std::lock_guard lock(mutex_);
    if (!shared_viewer_) return;
    viewer = *shared_viewer_;
  }
  const SoilField& soil = simulation.soil();
  const auto distance = [&](Key key) { return nearest(viewer, key.x * kPatchSize, key.z * kPatchSize, kPatchSize); };

  if (soil.version() != seen_) {
    soil.for_each_changed(seen_, [&](const ChangedTile& tile) {
      const Key key{tile.tx, tile.tz};
      Known& known = known_[key];
      if (distance(key) < kLoad) {
        share(key, make_patch(key, tile.cells, known));
        known.shared = true;
      } else if (known.shared) {
        give_up(key);
        known = {};
      }
    });
    seen_ = soil.version();
  }

  if (!scan_again_ && ground_distance(viewer, scanned_from_) < kScanStep) return;
  scanned_from_ = viewer;
  scan_again_ = false;
  int loads = 0;
  for (auto& [key, known] : known_) {
    const double d = distance(key);
    if (known.shared && d > kDrop) {
      give_up(key);
      known = {};
    } else if (!known.shared && d < kLoad) {
      if (!everything_now && ++loads > kMostLoads) {
        scan_again_ = true;
        break;
      }
      std::array<Cell, kArea> cells;
      for (int i = 0; i < kArea; ++i) {
        cells[static_cast<size_t>(i)] = soil.peek(key.x * kSide + i % kSide, key.z * kSide + i / kSide);
      }
      share(key, make_patch(key, cells.data(), known));
      known.shared = true;
    }
  }
}

void GroundView::look_from(const Vec3& viewer) {
  viewer_ = viewer;
  const std::lock_guard lock(mutex_);
  shared_viewer_ = viewer;
}

// The last samples of a tile lie on the first cells of the next one.
template <class F>
bool GroundView::any_tile_with(Key key, int lod, F&& f) {
  const int inside = (1 << lod) - 1;
  for (int dx = (key.x & inside) == 0 ? -1 : 0; dx <= 0; ++dx) {
    for (int dz = (key.z & inside) == 0 ? -1 : 0; dz <= 0; ++dz) {
      if (f(TileKey{lod, (key.x >> lod) + dx, (key.z >> lod) + dz})) return true;
    }
  }
  return false;
}

void GroundView::mark_changed(Key key) {
  for (int lod = 0; lod < kLevels; ++lod) {
    any_tile_with(key, lod, [&](const TileKey& tile) {
      const auto it = sent_.find(tile);
      if (it != sent_.end()) it->second = true;
      return false;
    });
  }
}

bool GroundView::complete(const TileKey& key) const {
  const int patches = 1 << key.lod;
  for (int z = 0; z <= patches; ++z) {
    for (int x = 0; x <= patches; ++x) {
      const auto it = patches_.find({key.x * patches + x, key.z * patches + z});
      if (it != patches_.end() && !it->second) return false;
    }
  }
  return true;
}

void GroundView::drop_given_up() {
  std::erase_if(given_up_, [&](const Key& key) {
    const bool awaited = any_tile_with(key, kLevels - 1, [&](const TileKey& tile) {
      const auto it = sent_.find(tile);
      return it != sent_.end() && it->second;
    });
    if (!awaited) patches_[key] = nullptr;
    return !awaited;
  });
}

void GroundView::build(const TileKey& key, Buffer& buffer) const {
  const int lod = key.lod, per_patch = kSide >> lod, patches = 1 << lod;
  for (int pz = 0; pz <= patches; ++pz) {
    for (int px = 0; px <= patches; ++px) {
      const Key at{key.x * patches + px, key.z * patches + pz};
      const auto it = patches_.find(at);
      const Patch* patch = it == patches_.end() ? nullptr : it->second.get();
      const int rows = pz == patches ? 1 : per_patch, columns = px == patches ? 1 : per_patch;
      for (int z = 0; z < rows; ++z) {
        for (int x = 0; x < columns; ++x) {
          const size_t to = static_cast<size_t>((pz * per_patch + z) * kSamples + px * per_patch + x);
          Surface surface;
          if (!patch) {
            const float wx = coordinate(at.x * kSide + (x << lod)), wz = coordinate(at.z * kSide + (z << lod));
            buffer.height[to] = world_->height(wx, wz);
            surface = untouched_surface(wx, wz);
          } else if (lod == 0) {
            const size_t from = static_cast<size_t>(z * kSide + x);
            buffer.height[to] = patch->height[from];
            surface = patch->surface[from];
          } else {
            const size_t from = static_cast<size_t>(coarse_offset(lod) + z * per_patch + x);
            buffer.height[to] = (*patch->untouched)[static_cast<size_t>((z << lod) * kSide + (x << lod))] + patch->change[from];
            surface = patch->coarse[from];
          }
          std::copy_n(surface.data(), 4, buffer.surface + 4 * to);
        }
      }
    }
  }
}

int GroundView::take(dt_tile* out, int max) {
  constexpr int kLast = kLevels - 1;
  std::unordered_map<Key, News, KeyHash> news;
  {
    const std::lock_guard lock(mutex_);
    news.swap(news_);
  }
  for (auto& [key, item] : news) {
    if (item.patch) {
      patches_[key] = std::move(item.patch);
      given_up_.erase(key);
      mark_changed(key);
    }
    if (item.given_up) given_up_.insert(key);
  }

  const auto distance_of = [&](const TileKey& key) {
    const double size = kPatchSize * (1 << key.lod);
    return nearest(viewer_, key.x * size, key.z * size, size);
  };
  if (ground_distance(viewer_, purged_from_) > kScanStep) {
    purged_from_ = viewer_;
    std::erase_if(sent_, [&](const auto& entry) {
      const auto& [key, changed] = entry;
      return distance_of(key) > kForget * kRadius[key.lod] && !(changed && key.lod == kLast && complete(key));
    });
  }

  using Choice = std::tuple<double, int, int, int>;
  std::vector<Choice> choices;
  for (int lod = 0; lod < kLevels; ++lod) {
    const double size = kPatchSize * (1 << lod), radius = kRadius[lod] + kMargin;
    const int x1 = static_cast<int>(std::floor((viewer_.x + radius) / size));
    const int z1 = static_cast<int>(std::floor((viewer_.z + radius) / size));
    for (int z = static_cast<int>(std::floor((viewer_.z - radius) / size)); z <= z1; ++z) {
      for (int x = static_cast<int>(std::floor((viewer_.x - radius) / size)); x <= x1; ++x) {
        const double distance = nearest(viewer_, x * size, z * size, size);
        if (distance > radius) continue;
        if (lod > 0 && farthest(viewer_, x * size, z * size, size) < kRadius[lod - 1] - kMargin) continue;
        const auto it = sent_.find({lod, x, z});
        if (it == sent_.end() || it->second) choices.push_back({distance, lod, z, x});
      }
    }
  }
  for (const auto& [key, changed] : sent_) {
    if (!changed || key.lod != kLast) continue;
    const double distance = distance_of(key);
    if (distance > kRadius[kLast] + kMargin && complete(key)) choices.push_back({distance, key.lod, key.z, key.x});
  }
  const size_t count = std::min(choices.size(), static_cast<size_t>(max));
  std::partial_sort(choices.begin(), choices.begin() + static_cast<std::ptrdiff_t>(count), choices.end());
  while (buffers_.size() < count) buffers_.push_back(std::make_unique<Buffer>());
  for (size_t i = 0; i < count; ++i) {
    const auto [distance, lod, z, x] = choices[i];
    build({lod, x, z}, *buffers_[i]);
    if (distance > kForget * kRadius[lod]) sent_.erase({lod, x, z});
    else sent_[{lod, x, z}] = false;
    out[i] = {.tx = x, .tz = z, .version = ++version_, .lod = static_cast<uint8_t>(lod), .height = buffers_[i]->height,
              .surface = buffers_[i]->surface};
  }
  drop_given_up();
  return static_cast<int>(count);
}

}  // namespace dt
