#pragma once

#include "libslic3r/ExPolygon.hpp"

namespace Slic3r {

// [r]evo stress-aligned infill. In a slender part of a layer (an arm, a rib, a beam) the bending and axial
// stresses run along the part, so the strongest infill there runs along its long axis. The long axis is the
// major principal axis of the area's second moments, a cheap stand-in for a stress analysis that holds for
// slender members. Returns the axis angle in radians in [0, pi), rounded to `step` so the angle stays the same
// from layer to layer, or a negative value when the shape is not at least `min_aspect` times longer than wide
// (in the sense of the second moments, so a rectangle of that aspect ratio) and has no long axis.
double principal_axis_angle(const ExPolygon &expolygon, double min_aspect = 2., double step = PI / 12.);

} // namespace Slic3r
