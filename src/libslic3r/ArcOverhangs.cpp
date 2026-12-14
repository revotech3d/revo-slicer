#include "ArcOverhangs.hpp"

#include <algorithm>
#include <cmath>

#include "ClipperUtils.hpp"
#include "libslic3r.h"

namespace Slic3r {

ArcOverhang arc_overhang(const ExPolygon &overhang, const ExPolygons &supported, coord_t spacing)
{
    ArcOverhang out;
    if (spacing <= 0 || supported.empty())
        return out;

    // The supported stretch of the overhang's outline: the part of the contour within half a line of the layer below.
    Polyline outline = overhang.contour.split_at_first_point();
    outline.points.push_back(outline.points.front());
    const Polylines anchors = intersection_pl(Polylines{outline}, offset(supported, 0.5f * float(spacing)));
    const Polyline *longest = nullptr;
    for (const Polyline &pl : anchors)
        if (!longest || pl.length() > longest->length())
            longest = &pl;
    if (!longest || longest->length() < 2. * spacing)
        return out;
    // Centre: the middle of the longest anchored stretch.
    Point centre = longest->points.front();
    {
        double half = 0.5 * longest->length(), run = 0.;
        for (size_t i = 0; i + 1 < longest->points.size(); ++i) {
            const Vec2d a = longest->points[i].cast<double>(), b = longest->points[i + 1].cast<double>();
            const double len = (b - a).norm();
            if (run + len >= half && len > 0.) {
                centre = (a + (b - a) * ((half - run) / len)).cast<coord_t>();
                break;
            }
            run += len;
        }
    }
    double r_max = 0.;
    for (const Point &p : overhang.contour.points)
        r_max = std::max(r_max, (p - centre).cast<double>().norm());

    Polygons coverage = to_polygons(supported);
    for (double r = 0.5 * spacing; r <= r_max + spacing; r += spacing) {
        // The circle, with segments of at most about half a millimetre.
        const int n = std::max(16, int(std::ceil(2. * PI * r / scale_(0.5))));
        Polyline circle;
        circle.points.reserve(n + 1);
        for (int i = 0; i <= n; ++i) {
            const double a = 2. * PI * i / n;
            circle.points.emplace_back(centre + Vec2d(r * std::cos(a), r * std::sin(a)).cast<coord_t>());
        }
        Polylines pieces = intersection_pl(Polylines{circle}, overhang);
        const Polygons reach = offset(coverage, float(spacing));
        Polylines kept;
        for (Polyline &piece : pieces)
            if (piece.length() > spacing && !intersection_pl(Polylines{piece}, reach).empty())
                kept.push_back(std::move(piece));
        if (kept.empty())
            continue;
        for (const Polyline &arc : kept)
            append(coverage, offset(arc, 0.5f * float(spacing) + 10.f));
        coverage = union_(coverage);
        append(out.arcs, std::move(kept));
    }
    out.covered = intersection_ex(ExPolygons{overhang}, coverage);
    return out;
}

} // namespace Slic3r
