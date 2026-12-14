#include "ZoneSweep.hpp"

#include <algorithm>
#include <cmath>

#include "BoundingBox.hpp"
#include "ClipperUtils.hpp"
#include "Point.hpp"
#include "Polygon.hpp"
#include "libslic3r.h"

namespace Slic3r {

ExPolygons zone_sweep_inward(const ExPolygons &islands, const ExPolygons &painted, double depth)
{
    // A stretch of the outline is painted where the painted region covers it; the region is grown a little, because
    // its edge runs along the outline.
    const ExPolygons covered = offset_ex(painted, float(scale_(0.05)));
    const BoundingBox covered_bbox = get_extents(covered);
    const double      step        = scale_(0.5);
    Polygons          quads;
    auto sweep = [&](const Polygon &polygon) {
        // Contours run counter-clockwise and holes clockwise, so the left normal points into the material for both.
        const Points &pts = polygon.points;
        for (size_t i = 0; i < pts.size(); ++i) {
            const Vec2d  a   = pts[i].cast<double>();
            const Vec2d  b   = pts[(i + 1) % pts.size()].cast<double>();
            const double len = (b - a).norm();
            if (len < SCALED_EPSILON)
                continue;
            const Vec2d dir    = (b - a) / len;
            const Vec2d inward = Vec2d(-dir.y(), dir.x()) * depth;
            // Long edges are tested piece by piece, so a partly painted edge sweeps its painted part only.
            const int pieces = std::max(1, int(std::ceil(len / step)));
            for (int k = 0; k < pieces; ++k) {
                const Vec2d p0 = a + (b - a) * (double(k) / pieces), p1 = a + (b - a) * (double(k + 1) / pieces);
                const Point mid((0.5 * (p0 + p1)).cast<coord_t>());
                if (!covered_bbox.contains(mid) || !std::any_of(covered.begin(), covered.end(), [&mid](const ExPolygon &e) { return e.contains(mid); }))
                    continue;
                Polygon quad;
                quad.points = {p0.cast<coord_t>(), p1.cast<coord_t>(), (p1 + inward).cast<coord_t>(), (p0 + inward).cast<coord_t>()};
                quads.emplace_back(std::move(quad));
            }
        }
    };
    for (const ExPolygon &island : islands) {
        sweep(island.contour);
        for (const Polygon &hole : island.holes)
            sweep(hole);
    }
    if (quads.empty())
        return {};
    // Neighbouring quads of a convex stretch leave thin wedges between them; closing fills them.
    return intersection_ex(closing_ex(union_ex(quads), float(scale_(0.1))), islands);
}

} // namespace Slic3r
