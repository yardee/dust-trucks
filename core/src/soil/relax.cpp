#include "soil/relax.h"

#include <algorithm>
#include <bit>
#include <cmath>

#include "soil/soil_field.h"

namespace dt {

namespace {

constexpr float kGravity = 9.81f;
constexpr float kDx = SoilField::kCellSize;
constexpr int kCells = kPadded * kPadded;
// Four neighbours at this share keep the explicit step free of oscillation.
constexpr float kMaxShare = 0.2f;
// A cell can lose this much through each side and still keep some soil.
constexpr float kMaxOutflow = 0.24f;
constexpr float kThinnestFlow = 5e-4f;
constexpr float kSmallestFlux = 1e-8f;
constexpr float kNeverFlows = 1e6f;
constexpr float kSlowest = 0.005f;
constexpr float kFastest = 15;

struct Edges {
  // Flux to +x or +z in metres of height; [row][column] with the padded layout.
  alignas(16) float x[kCells], z[kCells];
};

struct Scratch {
  alignas(16) float height[kCells], loose[kCells], density[kCells], moisture[kCells];
  alignas(16) float limit[kCells], share[kCells];
  // Mud piled too high to hold together: how much of it there is, where it starts to fall and how fast.
  alignas(16) float raised[kCells], stands[kCells], tumble[kCells];
  Edges volume, mass, water, metric;
  alignas(16) float push_x[kCells], push_z[kCells];
};

// Fills one direction of edges. `across` is the index distance over the edge, `along` parallel to it.
template <int across, int along>
void slope_flux(const Scratch& s, const float* hold, int row, int from, int to, float* __restrict flux,
                float* __restrict metric) {
  const float* __restrict h = s.height + row;
  const float* __restrict loose = s.loose + row;
  const float* __restrict limit = s.limit + row;
  const float* __restrict share = s.share + row;
  const float* __restrict raised = s.raised + row;
  const float* __restrict stands = s.stands + row;
  const float* __restrict tumble = s.tumble + row;
  hold += row;
  flux += row;
  metric += row;
  // Most rows are at rest; finding that out needs no root or division.
  uint32_t steep = 0;
  for (int i = from; i < to; ++i) {
    const float drop = h[i] - h[i + across];
    const float side = 0.25f * ((h[i - along] - h[i + along]) + (h[i + across - along] - h[i + across + along]));
    const float own = drop > 0 ? stands[i] : stands[i + across];
    const float natural = hold[i] > hold[i + across] ? hold[i] : hold[i + across];
    const float stable = own > natural ? own : natural;
    steep |= static_cast<uint32_t>(drop * drop + side * side > stable * stable);
  }
  if (!steep) {
    std::fill(flux + from, flux + to, 0.0f);
    std::fill(metric + from, metric + to, 0.0f);
    return;
  }
  for (int i = from; i < to; ++i) {
    const float drop = h[i] - h[i + across];
    const float side = 0.25f * ((h[i - along] - h[i + along]) + (h[i + across - along] - h[i + across + along]));
    const float squared = drop * drop + side * side;
    const float steepness = std::sqrt(squared);
    const bool forward = drop > 0;
    const float own = forward ? limit[i] : limit[i + across];
    const float natural = hold[i] > hold[i + across] ? hold[i] : hold[i + across];
    const float stable = own > natural ? own : natural;
    // The same test as above, so that both tiles at a border agree even when only one of them skips the row.
    const float excess = squared > stable * stable ? steepness - stable : 0.0f;
    const float loosely = forward ? stands[i] : stands[i + across];
    const float over = steepness - (loosely > natural ? loosely : natural);
    const float above = forward ? raised[i] : raised[i + across];
    const float falling = over > 0 ? (over < above ? over : above) : 0.0f;
    const float driven = drop * excess / (steepness + 1e-12f), tumbling = drop * falling / (steepness + 1e-12f);
    const float wanted = driven * (forward ? share[i] : share[i + across]) + tumbling * (forward ? tumble[i] : tumble[i + across]);
    const float most = kMaxOutflow * loose[i], least = -kMaxOutflow * loose[i + across];
    const float limited = wanted > most ? most : (wanted < least ? least : wanted);
    flux[i] = std::abs(limited) > kSmallestFlux ? limited : 0.0f;
    metric[i] = std::max(std::abs(driven), std::abs(tumbling));
  }
}

template <int across>
void add_push(const Scratch& s, const float* push, int row, int from, int to, float* flux) {
  for (int i = row + from; i < row + to; ++i) {
    const float pushed = std::max(push[i], 0.0f) * s.loose[i] + std::min(push[i + across], 0.0f) * s.loose[i + across];
    flux[i] = std::clamp(flux[i] + pushed, -kMaxOutflow * s.loose[i + across], kMaxOutflow * s.loose[i]);
  }
}

template <int across>
void carry(const Scratch& s, int row, int from, int to, const float* __restrict volume, float* __restrict mass,
           float* __restrict water) {
  const float* __restrict density = s.density + row;
  const float* __restrict moisture = s.moisture + row;
  volume += row;
  mass += row;
  water += row;
  for (int i = from; i < to; ++i) {
    const bool forward = volume[i] > 0;
    const float donor_density = density[i], other_density = density[i + across];
    const float donor_moisture = moisture[i], other_moisture = moisture[i + across];
    const float moved = volume[i] * (forward ? donor_density : other_density);
    mass[i] = moved;
    water[i] = moved * (forward ? donor_moisture : other_moisture);
  }
}

// `parameter(i)` yields the SoilStep of cell i.
template <class F>
void stable_slopes(Scratch& s, const float* __restrict dt, const float* __restrict ground, float flow_depth, float bank_height,
                   F&& parameter) {
  const float* __restrict loose = s.loose;
  const float* __restrict density = s.density;
  float* __restrict limit = s.limit;
  float* __restrict share = s.share;
  const float* __restrict height = s.height;
  float* __restrict raised = s.raised;
  float* __restrict stands = s.stands;
  float* __restrict tumble = s.tumble;
  for (int i = 0; i < kCells; ++i) {
    const SoilStep p = parameter(i);
    const float layer = loose[i] < flow_depth ? loose[i] : flow_depth;
    const float weight = density[i] * layer;
    const float yielding = p.yield / (weight + 1e-6f);
    const float steepest = p.repose > yielding ? p.repose : yielding;
    const float wanted = (p.slump + p.creep * weight * layer * layer) * dt[i];
    limit[i] = loose[i] > kThinnestFlow ? steepest : kNeverFlows;
    share[i] = wanted < kMaxShare ? wanted : kMaxShare;
    const float up = height[i] - ground[i] - bank_height;
    const float lying = p.tumble > 0 && up > kThinnestFlow ? (up < loose[i] ? up : loose[i]) : 0.0f;
    const float room = kMaxShare - share[i], quick = p.tumble * dt[i];
    raised[i] = lying;
    stands[i] = lying > 0 && p.heap < limit[i] ? p.heap : limit[i];
    tumble[i] = quick < room ? quick : room;
  }
}

// Ordering non-negative floats as integers lets the compiler vectorise the maximum.
int32_t max_bits(const float* values, int from, int to, int32_t largest) {
  for (int i = from; i < to; ++i) largest = std::max(largest, std::bit_cast<int32_t>(values[i]));
  return largest;
}

float usable_speed(float v) { return std::isfinite(v) ? std::clamp(v, -kFastest, kFastest) : 0.0f; }

float net_inflow(const Edges& e, int i) { return e.x[i - 1] - e.x[i] + (e.z[i - kPadded] - e.z[i]); }

template <class F>
void for_each_edge_of(int i, const Edges& flux, F&& f) {
  // f(neighbour, inflow)
  f(i - 1, flux.x[i - 1]);
  f(i + 1, -flux.x[i]);
  f(i - kPadded, flux.z[i - kPadded]);
  f(i + kPadded, -flux.z[i]);
}

// A cell takes over a foreign material once more of it arrives than was there.
void change_material(const Cell* before, Cell& cell, int i, const Scratch& s) {
  float foreign = 0;
  uint8_t material = cell.material;
  for_each_edge_of(i, s.mass, [&](int from, float mass) {
    if (mass > foreign && before[from].material != cell.material) {
      foreign = mass;
      material = before[from].material;
    }
  });
  if (foreign > s.loose[i] * s.density[i]) cell.material = material;
}

}  // namespace

FlowTable::FlowTable(const Materials& materials, const FlowSettings& settings)
    : flow_depth(settings.flow_depth), bank_height(settings.bank_height) {
  float fastest = 0;
  for (int id = 0; id < 256; ++id) {
    const Material& m = materials[std::min(id, materials.size() - 1)];
    const float cube = flow_depth * flow_depth * flow_depth;
    const bool viscous = m.viscosity > 0;
    soil[id] = {std::tan(m.repose) * kDx, m.yield / kGravity * kDx,
                viscous ? 0 : settings.slump_rate / (kDx * kDx),
                viscous ? kGravity / (3 * m.viscosity * settings.rest_stiffening) / (kDx * kDx) : 0,
                std::tan(m.heap) * kDx, viscous ? settings.slump_rate / (kDx * kDx) : 0};
    friction[id] = kGravity * std::tan(m.friction);
    yield[id] = m.yield;
    viscosity[id] = m.viscosity;
    fastest = std::max(fastest, soil[id].creep * m.density * cube);
  }
  max_step = fastest > 0 ? std::min(kMaxShare / fastest, 5.0f) : 5.0f;
}

FlowResult flow_tile(Cell* cells, const float* hold, const float* ground, const float (&step)[3][3], uint8_t open_sides,
                     const FlowTable& table) {
  Scratch s;
  FlowResult result;

  uint32_t velocity_bits = 0;
  int lowest = 255, highest = 0;
  alignas(16) float dt_of[kCells];
  uint8_t material[kCells];
  for (int z = 0; z < kPadded; ++z) {
    const float* row_step = step[z == 0 ? 0 : (z == kPadded - 1 ? 2 : 1)];
    std::fill_n(dt_of + z * kPadded, kPadded, row_step[1]);
    dt_of[z * kPadded] = row_step[0];
    dt_of[z * kPadded + kPadded - 1] = row_step[2];
  }
  for (int i = 0; i < kCells; ++i) {
    const Cell& c = cells[i];
    s.height[i] = c.base + c.loose;
    s.loose[i] = c.loose;
    s.density[i] = c.density;
    s.moisture[i] = c.moisture;
    velocity_bits |= (std::bit_cast<uint32_t>(c.vx) | std::bit_cast<uint32_t>(c.vz)) & 0x7fffffffu;
    material[i] = c.material;
    lowest = std::min<int>(lowest, c.material);
    highest = std::max<int>(highest, c.material);
  }
  if (lowest == highest) {
    const SoilStep only = table.soil[lowest];
    stable_slopes(s, dt_of, ground, table.flow_depth, table.bank_height, [&](int) { return only; });
  } else {
    stable_slopes(s, dt_of, ground, table.flow_depth, table.bank_height, [&](int i) { return table.soil[material[i]]; });
  }

  for (int z = 1; z <= kTileSide; ++z) {
    slope_flux<1, kPadded>(s, hold, z * kPadded, 0, kTileSide + 1, s.volume.x, s.metric.x);
  }
  for (int z = 0; z <= kTileSide; ++z) {
    slope_flux<kPadded, 1>(s, hold, z * kPadded, 1, kTileSide + 1, s.volume.z, s.metric.z);
  }

  const bool pushed = velocity_bits != 0;
  if (pushed) {
    for (int i = 0; i < kCells; ++i) {
      s.push_x[i] = usable_speed(cells[i].vx) * dt_of[i] / kDx;
      s.push_z[i] = usable_speed(cells[i].vz) * dt_of[i] / kDx;
    }
    for (int z = 1; z <= kTileSide; ++z) add_push<1>(s, s.push_x, z * kPadded, 0, kTileSide + 1, s.volume.x);
    for (int z = 0; z <= kTileSide; ++z) add_push<kPadded>(s, s.push_z, z * kPadded, 1, kTileSide + 1, s.volume.z);
  }

  const auto close = [&](Side side, float* flux, float* metric, int first, int stride) {
    if (open_sides & side) return;
    for (int k = 0, i = first; k < kTileSide; ++k, i += stride) {
      const float outwards = side == kWest || side == kNorth ? -flux[i] : flux[i];
      // Twice the settled slope, so that two tiles do not keep waking each other.
      if (metric[i] > 2 * kSettledSlope * kDx || (pushed && std::abs(outwards) > 2e-5f)) result.spills |= side;
      flux[i] = 0;
      metric[i] = 0;
    }
  };
  close(kWest, s.volume.x, s.metric.x, kPadded, kPadded);
  close(kEast, s.volume.x, s.metric.x, kPadded + kTileSide, kPadded);
  close(kNorth, s.volume.z, s.metric.z, 1, 1);
  close(kSouth, s.volume.z, s.metric.z, kTileSide * kPadded + 1, 1);

  int32_t steepest = 0, any_flux = 0;
  for (int z = 0; z <= kTileSide; ++z) {
    const int row = z * kPadded;
    if (z > 0) {
      steepest = max_bits(s.metric.x + row, 0, kTileSide + 1, steepest);
      for (int i = row; i <= row + kTileSide; ++i) any_flux |= std::bit_cast<int32_t>(s.volume.x[i]) & 0x7fffffff;
    }
    steepest = max_bits(s.metric.z + row, 1, kTileSide + 1, steepest);
    for (int i = row + 1; i <= row + kTileSide; ++i) any_flux |= std::bit_cast<int32_t>(s.volume.z[i]) & 0x7fffffff;
  }
  result.slope_excess = std::bit_cast<float>(steepest) / kDx;
  if (!any_flux && !pushed) return result;

  for (int z = 1; z <= kTileSide; ++z) {
    carry<1>(s, z * kPadded, 0, kTileSide + 1, s.volume.x, s.mass.x, s.water.x);
  }
  for (int z = 0; z <= kTileSide; ++z) {
    carry<kPadded>(s, z * kPadded, 1, kTileSide + 1, s.volume.z, s.mass.z, s.water.z);
  }

  Cell before[kCells];
  const bool mixed = lowest != highest;
  if (mixed || pushed) std::copy_n(cells, kCells, before);

  const float dt = step[1][1];
  int32_t largest_change = 0;
  for (int z = 0; z < kTileSide; ++z) {
    const int row = padded_index(0, z);
    uint32_t row_flux = 0;
    for (int i = row; i < row + kTileSide; ++i) {
      row_flux |= std::bit_cast<uint32_t>(s.volume.x[i - 1]) | std::bit_cast<uint32_t>(s.volume.x[i]) |
                  std::bit_cast<uint32_t>(s.volume.z[i - kPadded]) | std::bit_cast<uint32_t>(s.volume.z[i]);
    }
    if (!(row_flux & 0x7fffffffu) && !pushed) continue;
    alignas(16) float loose[kTileSide], density[kTileSide], moisture[kTileSide], change[kTileSide];
    for (int x = 0; x < kTileSide; ++x) {
      const int i = row + x;
      const float volume = net_inflow(s.volume, i);
      const float old_mass = s.loose[i] * s.density[i];
      const float mass = old_mass + net_inflow(s.mass, i);
      const float water = old_mass * s.moisture[i] + net_inflow(s.water, i);
      const float thickness = s.loose[i] + volume;
      loose[x] = thickness;
      density[x] = mass / thickness;
      moisture[x] = water / mass;
      change[x] = std::abs(volume);
    }
    largest_change = max_bits(change, 0, kTileSide, largest_change);
    for (int x = 0; x < kTileSide; ++x) {
      const int i = row + x;
      Cell& c = cells[i];
      const uint32_t flows = (std::bit_cast<uint32_t>(s.volume.x[i - 1]) | std::bit_cast<uint32_t>(s.volume.x[i]) |
                              std::bit_cast<uint32_t>(s.volume.z[i - kPadded]) | std::bit_cast<uint32_t>(s.volume.z[i])) &
                             0x7fffffffu;
      if (flows) {
        c.loose = loose[x];
        c.density = density[x];
        c.moisture = moisture[x];
        if (mixed) change_material(before, c, i, s);
      }
      if (!pushed) continue;

      float mass = s.loose[i] * s.density[i];
      float px = mass * usable_speed(before[i].vx), pz = mass * usable_speed(before[i].vz);
      for_each_edge_of(i, s.mass, [&](int from, float inflow) {
        const Cell& source = before[inflow > 0 ? from : i];
        px += inflow * usable_speed(source.vx);
        pz += inflow * usable_speed(source.vz);
        mass += inflow;
      });
      const float speed = mass > 0 ? std::sqrt(px * px + pz * pz) / mass : 0;
      const float depth = std::max(c.loose, 0.01f);
      const float drag = table.friction[c.material] + table.yield[c.material] / (c.density * depth);
      const float damping = 3 * table.viscosity[c.material] / (c.density * depth * depth);
      const float slowed = (speed - drag * dt) / (1 + damping * dt);
      if (slowed > kSlowest) {
        c.vx = px / mass * (slowed / speed);
        c.vz = pz / mass * (slowed / speed);
        result.moving = true;
      } else {
        c.vx = c.vz = 0;
      }
    }
  }
  result.height_change = std::bit_cast<float>(largest_change);
  return result;
}

}  // namespace dt
