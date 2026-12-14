# Perforation and tape of parts

These features print material that is meant to be torn by hand. The Belt has a continuous print, so it joins a series
into a tape; the fixed beds (Revon 600, 1200) join the parts of one plate into a frame and perforate the brim. The
perforation modifier works on both.

## Perforation modifier

`perforation`, `perforation_dash` and `perforation_gap` are region settings, used on a modifier volume. After the
infill step, `PrintObject::apply_perforation()` takes the union of the slices of the perforation regions in each layer
and cuts every extrusion of that layer which passes through it, the walls of the other regions included, into dashes
and gaps. The walls of a part belong to the region of the part, not to the modifier, so the cut works on geometry rather
than on regions.

- Outside the area a path is unchanged; inside it the printed length alternates between `dash` and `gap`.
- Odd layers start half a period later, so the gaps of neighbouring layers never line up into a hole.
- A cut loop or multi-path is replaced in its collection by plain paths; the G-code export accepts paths, multi-paths
  and loops in a collection, not a nested collection.
- The cut itself is `perforate_extrusions()` (`Perforation.hpp`), shared with the perforated brim.

## Perforated brim

`perforated_brim` (object setting): after the brim is made, `Print` cuts the brim extrusions within the brim gap plus
1.2 mm of the first-layer outline of each instance into 1 mm dashes and 1 mm gaps, so the brim tears off the part.

## Frame of parts (fixed bed)

`perforation_frame`, `perforation_frame_width`: on the first layer of a print by layer, `GCode::perforated_frame()`
joins every two parts that face each other across a gap of up to 25 mm and share a stretch of edge. The strip runs across
the gap at the middle of the shared stretch; as with the Belt links, every other line stops short of both parts. A strip
that would cross a third part is left out. The geometry is in plate coordinates, like the brim.

## Perforated links between Belt pieces

In the Sequential Belt mode (`flat_belt_mode = sequential`, `print_sequence = by object`) each piece can be joined to
the previous one by strips printed on the first layer (`flat_belt_perforation`, `flat_belt_perforation_links`,
`flat_belt_perforation_width`). `GCode::flat_belt_perforated_links()` writes them before the first layer of the piece:

- The previous piece is the same object, carried forward by the belt advance (depth, skirt and brim plus
  `flat_belt_object_gap`), so its back edge is this piece's back edge shifted by the advance.
- Each strip is a set of lines across the gap, from this piece's front edge to the previous piece's back edge, found by
  intersecting a line at that X with the first-layer slices.
- Every other line stops 1.5 mm short of both pieces: the strip is weaker there and tears along that line.
- When the links do not fit side by side, one band covers the width of the piece (the "tape" variant).
- With one object the printer loops the piece (`SDCARD_LOOP_BEGIN`), so the links are written inside the loop body and
  every repeated piece gets them; the first piece of a job has strips that end on the empty belt.

Constraints: the links join pieces of the same object only, and the gap must keep the toolhead clear of the previous
piece, so a short gap suits only low parts.

The Flight plan offers the link variants (off, thin, wide, tape, custom). Edit > Perforation (`RevoTapeWizard.cpp`)
opens the tape of parts on a Belt printer and the frame of parts and perforated brim on a fixed bed.
