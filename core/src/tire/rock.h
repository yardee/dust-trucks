#pragma once

#include "base/vec.h"

namespace dt {

// Rigid ellipsoid, may be partly buried.
struct Rock {
  Vec3 pos, radii;
  Quat rot;
};

}  // namespace dt
