#pragma once

#include <cstdint>

#include "soil/materials.h"

namespace dt {

struct Cell;

// A tile with a one-cell border copied from its neighbours.
constexpr int kTileSide = 32;
constexpr int kPadded = kTileSide + 2;
constexpr int padded_index(int x, int z) { return (z + 1) * kPadded + x + 1; }

enum Side : uint8_t { kWest = 1, kEast = 2, kNorth = 4, kSouth = 8 };  // north is -z

struct FlowSettings {
  float slump_rate;       // m2/s, soils without viscosity
  float flow_depth;       // m, thickness of the surface layer that moves
  float rest_stiffening;  // viscosity at rest relative to the stirred value in the material file
  float bank_height;      // m, churned mud up to this height holds together and only creeps
};

struct SoilStep {
  float repose;  // height difference between neighbouring cells at the angle of repose
  float yield;   // the same for the yield stress, times the weight of the moving layer
  float slump, creep;
  float heap;     // as repose, for mud piled higher above the untouched ground than it holds together
  float tumble;   // 1/s, how fast that part falls apart
};

struct FlowTable {
  // One entry per possible material byte keeps a wrong id in a cell harmless.
  SoilStep soil[256];
  float friction[256], yield[256], viscosity[256];
  float flow_depth, bank_height;
  float max_step;  // s, longest step in which the most fluid soil still moves at its true rate

  FlowTable(const Materials& materials, const FlowSettings& settings);
};

struct FlowResult {
  float slope_excess = 0;  // steepest part that still flows, above its stable slope
  float height_change = 0;
  uint8_t spills = 0;  // sides where soil would flow into a closed neighbour
  bool moving = false;
};

// Moves soil inside one tile. Fluxes through an open side are computed identically by both tiles, so
// mass is conserved without communication. `step` holds the time step of the tile and its neighbours,
// [row][column]; a flux uses the step of the tile it leaves. `hold` is the largest height difference
// that is stable because the untouched ground already has it, `ground` the height of that ground.
FlowResult flow_tile(Cell* padded, const float* hold, const float* ground, const float (&step)[3][3], uint8_t open_sides,
                     const FlowTable& table);

// Slope above the stable one that is treated as settled.
constexpr float kSettledSlope = 0.01f;

}  // namespace dt
