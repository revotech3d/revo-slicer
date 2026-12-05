# Half-height outer walls

`outer_wall_half_layers` (per region) prints the outer wall of a sloped layer as two beads of half the layer height, so the steps a slope shows on the surface are half as tall while the rest of the layer keeps its full height. The code is in `src/libslic3r/HalfHeightWalls.{hpp,cpp}`, called at the end of `PrintObject::make_perimeters()`.

## Where the half beads go

The outer walls of every layer are collected as lines before any layer is changed. A layer's outer wall is centred at the middle of the layer, so the walls of the layers below and above give the wall position half a layer lower and higher. The lower bead (centred a quarter layer below the middle) is moved a quarter of the way from each point towards the nearest point of the wall below, and the upper bead a quarter of the way towards the wall above.

A point moves only when the neighbouring wall is closer than the wall width. Vertical walls stay where they are, and so do the edges of overhangs, ledges and the last layer (no wall above). A wall in which no point would move by 0.01 mm is left whole: only sloped walls pay for the second loop.

## How it is printed

- The lower bead is a copy of the wall with every point `z_contoured` half a layer down. The G-code generator extrudes a contoured path at `(h + dz) / h` of its flow, here one half.
- The upper bead is the wall itself, moved, with half its `mm3_per_mm`.
- Both go into a `no_sort` collection with the lower bead first, so the upper bead always lands on the lower one.

Loops, multi-paths and single paths are handled alike, so the classic and the Arachne wall generators both work. Walls that are already contoured (staggered walls, Z contouring) and sloped scarf-seam loops are left alone. The first layer is never split.
