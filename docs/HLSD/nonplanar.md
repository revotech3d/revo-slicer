# Non-planar layers

`nonplanar_layers` (per object) prints every layer above the first two as a curved surface, and the last one follows the top of the object. The top has no steps, and the layers run along the surface instead of cutting across it, which helps both the look and the strength of the top shell.

The code is in `src/libslic3r/NonPlanar.{hpp,cpp}`.

## Column map

The whole slicing pipeline (walls, infill, supports, Arachne) works on flat layers. So instead of replacing it, the object is deformed before slicing and the G-code is deformed back afterwards. The map keeps X and Y and is linear in Z inside each column:

- `h(x, y)` is the top of the object seen from above, rasterised from the up-facing triangles on a 0.5 mm grid.
- `g(x, y)` brings `h` to the toolhead clearance angle `a`. Two surfaces of slope at most `tan(a)` touch `h` wherever it is gentle enough: the lower envelope `min_q h(q) + tan(a) |p - q|` (`<= h`) and the upper envelope `max_q h(q) - tan(a) |p - q|` (`>= h`). Where `h` is too steep the curved layers leave the top and that part of it gets ordinary steps. A pit or the foot of a steep wall pulls the lower envelope down around it, a peak pulls the upper one up, so `g` is the envelope that misses fewer nodes of the top by more than half a layer (the lower one on a tie). A funnel that drops to a thin lip is the typical case for the upper one: the lower envelope would follow a cone from the lip over the whole part, the upper one follows the top everywhere except in the funnel.
- `k(x, y) = (g - z_base) / (top - z_base)` is the thickness ratio of the layers in that column.
- Flattening (mesh, before slicing): `z' = z_base + (z - z_base) / k` above `z_base`.
- Curving (G-code, after export): `z = z_base + (z' - z_base) * k`, and the extrusion of each piece is multiplied by `k`.

`z_base` is the top of the second layer, so the first layers lie flat on the bed. `top` is a whole number of layers above `z_base`, chosen to balance the thinnest and the thickest layers (`sqrt(min * max)` of `g - z_base`), so the last layer of the flattened mesh is exactly `g`. A curved layer is `(g - z_base) / count` thick, so the count is then clamped so that the thinnest and the thickest curved layers stay within the layer height limits of every nozzle the object prints with (`min_layer_height` / `max_layer_height`, 75 % of the nozzle diameter when unset). Where no count covers the whole top, `k` is clamped to the limits column by column: those columns keep the nearest printable thickness, their top gets ordinary steps, and the export warns with the share of the top concerned. Clamping does not steepen the layers, because a clamped `k` changes no faster than `k`. Where the model is steeper than `a`, its top leaves `g`: above `g` it sticks out over the flat top, below `g` the curved layers cut it, and either way it is printed with steps.

`nonplanar_gap_width` bridges narrow gaps in the top before `g` is computed: `h` gets a morphological closing (dilation then erosion over a disc of half the gap width, ignoring nodes outside the footprint). Slots between lamellae or ribs no longer pull `g` down, so the curved layers follow the tops of the lamellae; the bottoms of the slots become top surfaces of inner layers and keep their steps. The map stays exact per column, because flattening and curving use the same `k`.

Because the slope of `g` is bounded, `k` and with it the extrusion multiplier change gradually: neighbouring 1 mm pieces of a curved line differ by a few percent at most.

The clearance angle comes from the toolhead outline. `hotend_model` picks a built-in 3D model of the hotend (`HotendModel.{hpp,cpp}`): the E3D V6 nozzle cone and hex and its 16 x 20 mm heater block beside the nozzle, optionally with a silicone sock. The model is reduced to a profile around the nozzle axis by taking the lowest point at every radius in any direction, so it holds whichever way the block faces; for a bare V6 the far corner of the block limits the angle to about 16°. Revon printers carry a Cartographer probe 21.1 mm behind the nozzle with its underside 2.6 mm above the tip, which the model includes. Parts of the outline higher above the tip than the curved layers can rise (the object's height above the flat base) can never touch them and are skipped, so a low curved top keeps the hotend's angle (about 20°) and only a top rising more than 2.6 mm is held to the probe's angle (about 4.5°). With `hotend_model` set to Custom the outline is `nozzle_shape`: points `(r, z)` around the tip, `r` from the nozzle axis and `z` above the tip, and the angle is the smallest `atan(z / r)`. The fan duct is left out on purpose, because it can be reshaped, while the nozzle and the heater block cannot. Without a shape the angle is `atan(flat_belt_head_clearance_z / flat_belt_head_clearance_y)`, the reach of the nozzle below the whole toolhead over the distance to its edge.

## Conical mode

`nonplanar_conical_angle` replaces the column map by cones around the centre of the object's footprint, for overhangs rather than tops. A cone lowered outwards (positive angle) puts every point of an outward overhang on the layer below it; a negative angle serves inward overhangs. With `s(x, y) = -r tan(a)`, `r` the distance from the centre and `a` the angle clamped to the toolhead clearance angle:

- Curving: `z = z' + s * clamp((z' - z_base) / R, 0, 1)`.
- Flattening is the closed-form inverse: linear inside the ramp, `z' = z - s` above it.
- Extrusion is scaled by the curved thickness of the layer over the flat one, `1 + s / R` inside the ramp and `1` above it.

`nonplanar_conical_center` moves the centre off the middle of the footprint, onto the axis of an off-centre hole for instance. With `nonplanar_conical_ring` > 0, `r` is the distance from a ring of that radius around the centre, `r = | |p - c| - R0 |`: the layers fall away on both sides of the ring like a roof bent into a circle, so a torus leans on the layer below on its outer and on its inner side.

`nonplanar_overhang_lean` uses the same map with `r` the distance from the footprint of the first layers instead of from the centre: the grid nodes where the model has material at or below `z_base`, spread by a two-pass chamfer distance transform and sampled bilinearly. Above the footprint `s = 0` and the layers stay flat; outside it they drop by the clearance angle per millimetre, so every overhang, on any side and of any shape, leans on the layer below, and the part that stands on the bed keeps flat layers. The chamfer distance grows up to 8 % faster than the true one, so the slope is divided by 1.0824 to stay within the clearance angle. The angle is always the clearance angle and `nonplanar_conical_angle` is ignored.

The ramp `R` lets the cones grow out of the flat base without dipping below it. `R` is a whole number of layers, large enough that the ramp layers stay within half a layer of the nominal height and inside the nozzle's layer height limits. Cones lowered outwards make the flattened mesh taller than the object, so `slice_volumes()` appends layers of the same height up to the flattened top. The top of the object is printed in conical layers like the rest, and there is no slope direction.

## Pipeline hooks

- `PrintObject::build_nonplanar_field()` (in `PrintObjectSlice.cpp`) builds the map from the object's model parts in the slicing frame once the layers exist, and `slice_volume()` slices every volume through `NonPlanarField::flatten()`. Flattening first splits edges above `z_base` that are longer than 1 mm in XY. The split depends only on the edge, so both triangles of a shared edge split it the same way and the mesh stays watertight.
- `GCode` runs `NonPlanarGCode::process_layer()` on each layer's G-code right after `process_layer()`, before the cooling buffer. G0/G1 moves above `z_base` are cut into pieces of at most 1 mm. Each piece gets the Z of the curved layer, with any lift added on top, so travels follow the layer instead of cutting through printed material. Arcs keep their XY and only get the curved Z.

- `NonPlanarField::slope_direction()` is the dominant downhill direction of `g` (gradients averaged as doubled angles, weighted by their squared length; undefined when less than a third of the slope agrees, as on a dome). With `nonplanar_top_along_slope`, `Fill` lays the top surfaces and the ironing along it, because lines across a slope show as stripes.
- `PrintObject::is_support_necessary()` skips its check under the column map: it measures the flattened layers, where a column stretched more than its neighbour shows a false cantilever at its edge. The conical mode keeps the check.
- `nonplanar_slope_flow` scales the extrusion of each curved piece by `1 + share * (length along the slope / length seen from above - 1)`. A curved layer is thick `k` times the flat one measured vertically, which already gives a bead of the right volume, so the default share is 0 and the option is for steep tops that test underextruded.
- `NozzleClearance` checks every curved move against the outline of `nozzle_shape` (or the Belt toolhead clearance without one): a grid of the highest printed point per 0.5 mm cell, and for each piece the lowest tip Z at which the outline stays above every cell in its reach. A travel that would hit the print is lifted 0.2 mm above that height, which fixes it. An extrusion cannot move, so it is counted, and the export warns with the count, the first place and what to measure and enter. With an outline that matches the nozzle the curved layers cannot collide, because their slope is bounded by the same outline, so the warning means the outline is wrong.
- Ironing needs no special case: the ironing pass of the top layer is curved by `NonPlanarGCode` like every other move of that layer, so it irons the curved surface.

## Constraints

`Print::validate()` refuses the combinations the map cannot express. Non-planar layers need:

- a single object instance, because the G-code filter carries one map;
- no tilted belt and no moving flat-belt mode (a flat belt in the Fixed bed mode is an ordinary bed);
- no spiral vase or raft;
- arc fitting off;
- Z contouring off.

`build_nonplanar_field()` requires a constant layer height above the first layer, an object at least four layers tall and a top at least two layers above `z_base` somewhere. When one of these fails, or the map cannot be built, the object is printed with flat layers and the slicing step carries a warning that says why, instead of refusing to slice.

## Radial top surfaces

The `radial` and `turbine` surface patterns (`FillRadial`) lay spokes out from the center of the object, moved by `nonplanar_conical_center`. On a funnel, a dome or a cone the spokes run down the slope instead of across it, which is where flat line patterns show stripes. The spokes spread out, so wherever the gap between two neighbours reaches twice the line spacing a new spoke starts halfway between them; the spacing never exceeds twice the line spacing. `turbine` bends the spokes into logarithmic spirals at 40° to the radius, and the same doubling radii apply because the gap across a spiral grows with the radius as well. Neighbouring spokes run in opposite directions, out along one and back along the next. The patterns are ordinary fills, so with non-planar layers they are generated on the flattened layer and curved with it like any other path.
