#pragma once

#include "ExPolygon.hpp"

namespace Slic3r {

// [r]evo zone painting: extends a zone painted on the outline of the islands of a layer straight into the material,
// `depth` deep (scaled), along the inward normal of every painted stretch of the outline. `painted` is the region the
// painting segmentation assigned to the zone; the stretches of the outline it covers are the painted ones.
ExPolygons zone_sweep_inward(const ExPolygons &islands, const ExPolygons &painted, double depth);

} // namespace Slic3r
