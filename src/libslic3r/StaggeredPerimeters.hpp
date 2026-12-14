#pragma once

#include <cstddef>

namespace Slic3r {

class ExtrusionEntityCollection;

// Staggered ("brick layer") walls: every odd wall (inset 1, 3, ...) is printed half a layer higher than
// the even walls of its layer, so the walls interlock vertically like bricks and a crack between two
// layers cannot run straight through the wall.
//
// Layer 0 is printed flat. On layer 1 the odd walls start on the flat layer 0 and end half a layer above
// layer 1, so they extrude 1.5 times the flow. Layers 2 to n - 2 print the odd walls raised, at the
// normal flow, as they sit on the raised walls below. The last layer prints them flat at half the flow
// to fill the half layer left under the top. Raised walls are printed after the flat ones of the same
// group, so the nozzle never passes over a wall standing above the layer.
//
// The raise is carried by the paths' z (z_contoured), which the G-code generator already turns into Z
// moves; the flow change is applied to mm3_per_mm, compensating the generator's own (h + dz) / h scaling.
void apply_staggered_perimeters(ExtrusionEntityCollection &perimeters, size_t layer_idx, size_t layer_count, double layer_height);

// Interlocking walls: the perimeter generator moves the inner walls of odd layers inward by half a spacing, so each
// rests on the joint between two walls below; this scales the inner walls' flow (above the first layer) by `flow`
// so they press into that groove. The layer height is unchanged.
void apply_interlocking_flow(ExtrusionEntityCollection &perimeters, double flow);

} // namespace Slic3r
