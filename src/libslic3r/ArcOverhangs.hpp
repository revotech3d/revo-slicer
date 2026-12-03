#pragma once

#include "ExPolygon.hpp"
#include "Polyline.hpp"

namespace Slic3r {

// Arc overhangs: an overhang that would otherwise hang in the air is filled with concentric arcs that grow
// out of the supported edge. The first arc is tiny and sits on the lower layer, and every next arc is one
// line width further out and leans on the previous one, so a 90 degree overhang prints without supports.
// After the idea of Steven McCulloch's "Arc Overhangs"; written for [r]evo Slicer.
struct ArcOverhang
{
    Polylines  arcs;    // inner to outer, in print order
    ExPolygons covered; // area the arcs fill, to be taken out of the infill
};

// `overhang`: one unsupported island of a layer; `supported`: the layer below; `spacing`: distance between
// arcs (scaled). The arcs are centred on the middle of the longest supported stretch of the overhang's
// outline, and an arc piece is kept only if it touches the supported area or the arcs placed before it.
ArcOverhang arc_overhang(const ExPolygon &overhang, const ExPolygons &supported, coord_t spacing);

} // namespace Slic3r
