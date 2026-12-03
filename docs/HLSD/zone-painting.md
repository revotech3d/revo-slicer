# Zone painting

Zone painting marks parts of a model that print at a different nozzle temperature: reinforced zones, where a hotter nozzle bonds the layers better, and lightweight zones, where a hotter nozzle foams a lightweight filament (LW-PLA) more. It is the painted counterpart of a modifier carrying `zone_nozzle_temperature_offset`, for zones that follow the surface of the model rather than a box or a cylinder.

## Data

Each model part carries `ModelVolume::zone_facets`, a `FacetsAnnotation` like the support, seam, color and fuzzy skin paint. `ENFORCER` marks reinforced zones and `BLOCKER` lightweight ones. The paint goes into the 3MF as a `paint_zone` attribute on the painted triangles only, so a project without zones is written exactly as before, and a build without the feature reads the project and drops the paint.

## Regions

When an object is zone painted, `generate_print_object_regions()` gives every region the layers can hold (the volume regions of parts and modifiers, the color painted regions and the fuzzy skin painted regions) a reinforced and a lightweight copy, `PrintObjectRegions::ZonePaintedRegion`. A copy differs from its parent only in `zone_nozzle_temperature_offset`, set to the parent's `zone_paint_reinforced_offset` or `zone_paint_light_offset`. A copy points at its parent region directly rather than by index into one of the region lists, because its parent can come from any of them. `verify_update_print_object_regions()` recomputes the copies from their parents after the other painted regions, so a change of the two offsets updates the copies in place.

## Slicing

`zone_segmentation_by_painting()` runs the common painting segmentation with three states. Painted tops and bottoms reach into the layers below and above them, so a zone fills the volume under the painted surface. Unpainted tops and bottoms do not: on a rounded part nearly every layer lies within the shell thickness of a top or a bottom, and treated as a colour of its own the unpainted shell would cut the painted sides away (`IncludeTopAndBottomLayers::PaintedOnly`). The segmentation alone splits a layer between the painted and the unpainted outline, so a zone painted on one side of a part would stop halfway through it. `zone_sweep_inward()` therefore sweeps every painted stretch of the outline along its inward normal: the zone reaches straight through the part behind the paint, or `zone_paint_depth` deep. Where a reinforced and a lightweight sweep meet, the reinforced zone keeps the overlap. `apply_zone_segmentation()` runs after the color and fuzzy skin segmentation and moves the covered part of every layer region into the matching copy. From there on the copies are ordinary regions, and the G-code export switches the temperature where their walls and infill start, as it does for modifiers.
