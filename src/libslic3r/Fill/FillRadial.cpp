#include "FillRadial.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/libslic3r.h"

namespace Slic3r {

Polylines FillRadial::spokes(const Point &center, double r_in, double r_out, double spacing, double curl_deg, double step)
{
    Polylines out;
    if (spacing <= 0. || r_out <= r_in)
        return out;
    // The first spokes start where the circle is long enough for at least 8 of them.
    const double r0    = std::max(r_in, 8. * spacing / (2. * PI));
    const size_t n0    = std::max<size_t>(8, size_t(std::ceil(2. * PI * r0 / spacing)));
    const double tan_c = std::tan(std::clamp(curl_deg, -75., 75.) * PI / 180.);
    // Spoke k of a ring of n spokes starts at radius r_start; a spiral keeps the angle tan_c * ln(r / r0) off the radius.
    auto spoke = [&](size_t k, size_t n, double r_start) {
        Polyline     pl;
        const double a0    = 2. * PI * double(k) / double(n);
        const int    count = std::max(2, int(std::ceil((r_out - r_start) / step)) + 1);
        for (int i = 0; i < count; ++i) {
            const double r = r_start + (r_out - r_start) * double(i) / double(count - 1);
            const double a = a0 + tan_c * std::log(r / r0);
            pl.points.emplace_back(center + Point(coord_t(std::lround(r * std::cos(a))), coord_t(std::lround(r * std::sin(a)))));
        }
        return pl;
    };
    // Ring of the first spokes, then every time the gap doubles a ring of new spokes halfway between the old ones.
    // On a spiral the gap across the spokes grows with r as well (the angle to the radius is constant), so the same
    // doubling radii apply.
    struct Spoke { double angle; Polyline pl; };
    std::vector<Spoke> all;
    size_t n = n0;
    for (double r_start = r0; r_start < r_out; r_start *= 2., n *= 2)
        for (size_t k = 0; k < n; ++k) {
            if (n != n0 && k % 2 == 0)
                continue;
            all.push_back({2. * PI * double(k) / double(n), spoke(k, n, r_start == r0 ? r0 : r_start)});
        }
    std::sort(all.begin(), all.end(), [](const Spoke &a, const Spoke &b) { return a.angle < b.angle; });
    out.reserve(all.size());
    for (Spoke &s : all)
        out.emplace_back(std::move(s.pl));
    return out;
}

void FillRadial::_fill_surface_single(const FillParams              &params,
                                      unsigned int                   /* thickness_layers */,
                                      const std::pair<float, Point> & /* direction */,
                                      ExPolygon                      expolygon,
                                      Polylines                     &polylines_out)
{
    const Point center = this->bounding_box.center() +
                         Point(coord_t(scale_(this->pattern_center_offset.x())), coord_t(scale_(this->pattern_center_offset.y())));
    // Radii the area spans around the center.
    double r_min = std::numeric_limits<double>::max(), r_max = 0.;
    for (const Polygon *poly : {&expolygon.contour}) {
        for (const Point &p : poly->points)
            r_max = std::max(r_max, (p - center).cast<double>().norm());
    }
    if (expolygon.contains(center))
        r_min = 0.;
    else
        for (const Line &l : expolygon.lines())
            r_min = std::min(r_min, std::sqrt(l.distance_to_squared(center)));
    const double spacing = scale_(this->spacing) / std::max(params.density, 0.01f);
    Polylines    lines   = spokes(center, std::max(0., r_min - spacing), r_max + spacing, spacing, m_curl_deg, scale_(0.5));
    // Clip each spoke on its own and keep the pieces in order around the center, alternating their direction.
    bool outwards = true;
    for (Polyline &spoke : lines) {
        Polylines pieces = intersection_pl(Polylines{std::move(spoke)}, expolygon);
        if (pieces.empty())
            continue;
        std::sort(pieces.begin(), pieces.end(), [&center](const Polyline &a, const Polyline &b) {
            return (a.first_point() - center).cast<double>().squaredNorm() < (b.first_point() - center).cast<double>().squaredNorm();
        });
        if (!outwards) {
            std::reverse(pieces.begin(), pieces.end());
            for (Polyline &p : pieces)
                p.reverse();
        }
        for (Polyline &p : pieces)
            if (p.length() > scale_(this->spacing))
                polylines_out.emplace_back(std::move(p));
        outwards = !outwards;
    }
}

} // namespace Slic3r
