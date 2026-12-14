#pragma once

#include "ExPolygon.hpp"
#include "ExtrusionEntityCollection.hpp"

namespace Slic3r {

// [r]evo perforation: cuts every extrusion of `coll` (recursively) that passes through `area` into printed dashes of
// `dash` mm and gaps of `gap` mm, so the part tears by hand along the area. Outside the area the paths stay whole.
// `phase` (mm) shifts the pattern, so neighbouring layers can place their gaps between each other's. A cut loop or
// multi-path is replaced in its collection by plain paths, because the G-code export takes paths, multi-paths and loops
// in a collection, not a nested collection.
void perforate_extrusions(ExtrusionEntityCollection &coll, const ExPolygons &area, double dash, double gap, double phase);

} // namespace Slic3r
