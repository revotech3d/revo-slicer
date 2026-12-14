#pragma once

#include <string>
#include <vector>

#include "Point.hpp"

namespace Slic3r {

// [r]evo: a 3D model of the hotend under the nozzle tip, for the non-planar clearance angle and the collision
// check. Revon printers use the DropEffect neXtG UHF; the E3D V6 is the other model. Each has the nozzle (cone and 7 mm hex), and the heater block, which sits off
// the nozzle axis. The fan duct is left out on purpose: a duct can be reshaped, the hotend cannot.
//
// The non-planar code works with a profile around the axis, points (r, z): r from the nozzle axis, z above the
// tip. hotend_profile() turns the 3D model into one by taking, at every radius, the lowest point of the model
// in any direction, so the profile is safe whichever way the heater block faces.
enum class HotendModel { Custom, E3DV6, E3DV6Sock, DropEffectNextGUHF, DropEffectNextGUHFCartographer };

// The underside of the model at (x, y) from the nozzle axis: the height above the tip of its lowest point there,
// or a negative value where the model has nothing.
double hotend_underside(HotendModel model, const Vec2d &p);

// Profile (r, z) every `step` mm out to the far corner of the heater block. Empty for Custom.
std::vector<Vec2d> hotend_profile(HotendModel model, double step = 0.5);

} // namespace Slic3r
