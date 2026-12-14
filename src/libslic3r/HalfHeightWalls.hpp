#pragma once

#include "Line.hpp"

namespace Slic3r {

class ExtrusionEntityCollection;

// Half-height outer walls: on a sloped wall the outer wall of each layer is printed as two loops of half
// the layer height, so the steps on the surface are half as tall.
//
// The lower loop (z_contoured, half a layer down) sits a quarter of the way from this layer's outer wall
// towards the one below, the upper loop a quarter of the way towards the one above: the centres of the two
// half beads, with the outer walls of the neighbouring layers taken as the wall at their mid-heights. The
// G-code generator extrudes the lower loop at (h - h/2) / h of its flow; the upper loop gets half the flow.
// A point moves only where the neighbouring wall is closer than one wall width, so vertical walls and
// the edges of overhangs and ledges stay as they are, and a loop that would not move is left whole.
//
// Lines of the outer walls (erExternalPerimeter) of a layer, to pass as `below` / `above` for its neighbours.
Lines external_wall_lines(const ExtrusionEntityCollection &perimeters);

void apply_half_height_walls(ExtrusionEntityCollection &perimeters, const Lines &below, const Lines &above, double layer_height);

} // namespace Slic3r
