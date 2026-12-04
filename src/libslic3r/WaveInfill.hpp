#pragma once

#include "ExPolygon.hpp"
#include "ExtrusionEntity.hpp"

namespace Slic3r {

class ExtrusionEntityCollection;

// Wave infill: the sparse infill of every odd layer rises and falls in a gentle wave, and the even layer
// above fills the troughs, so consecutive infill layers interlock in Z instead of meeting on a flat plane.
//
// Odd layer (raise = true): inside `area` each infill point is lifted by
//     dz(x, y) = amplitude * (1 - cos(2 pi x / wavelength) * cos(2 pi y / wavelength)) / 2,   0 <= dz <= amplitude,
// carried by the contoured path z; the G-code generator then extrudes (h + dz) / h, which fills the gap down
// to the flat layer below.
// Even layer (raise = false): the infill stays flat and inside `area` its flow is scaled by (h - dz) / h,
// because it sits on the wave of the layer below. Paths are cut into pieces of at most `max_segment`.
// `area` must be where both layers have this kind of infill, so a raised wave never meets another kind.
// `role` picks the paths: sparse infill (wave_infill), solid infill inside the part (wave_solid_infill) or the top
// surface (wave_top_surface: the top layer is only raised, so the wave stays on the surface as a texture).
void apply_wave_infill(ExtrusionEntityCollection &fills, bool raise, const ExPolygons &area, double layer_height,
                       double amplitude, double wavelength, double max_segment = 1., ExtrusionRole role = erInternalInfill);

// dz of the wave at (x, y), mm.
double wave_infill_dz(double x, double y, double amplitude, double wavelength);

} // namespace Slic3r
