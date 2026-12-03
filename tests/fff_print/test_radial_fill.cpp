#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>
#include <memory>

#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Fill/FillBase.hpp"
#include "libslic3r/Fill/FillRadial.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/Polygon.hpp"
#include "libslic3r/Polyline.hpp"
#include "libslic3r/Surface.hpp"
#include "libslic3r/libslic3r.h"

using namespace Slic3r;

namespace {

Polygon circle(double r, int n = 360)
{
    Polygon p;
    for (int i = 0; i < n; ++i)
        p.points.emplace_back(coord_t(scale_(r * std::cos(2. * PI * i / n))), coord_t(scale_(r * std::sin(2. * PI * i / n))));
    return p;
}

// Largest angular gap between neighbouring spokes at radius r, as an arc length in mm.
double largest_gap(const Polylines &lines, double r)
{
    std::vector<double> angles;
    for (const Polyline &pl : lines)
        for (size_t i = 1; i < pl.size(); ++i) {
            const double r0 = unscale<double>(pl.points[i - 1].cast<double>().norm()), r1 = unscale<double>(pl.points[i].cast<double>().norm());
            if ((r0 - r) * (r1 - r) <= 0.) {
                angles.push_back(std::atan2(double(pl.points[i].y()), double(pl.points[i].x())));
                break;
            }
        }
    std::sort(angles.begin(), angles.end());
    double gap = 2. * PI - (angles.back() - angles.front());
    for (size_t i = 1; i < angles.size(); ++i)
        gap = std::max(gap, angles[i] - angles[i - 1]);
    return gap * r;
}

} // namespace

TEST_CASE("Radial spokes keep their spacing as they spread out", "[RadialFill]")
{
    const double spacing = 0.45;
    const Polylines lines = FillRadial::spokes(Point(0, 0), scale_(20.), scale_(52.), scale_(spacing), 0., scale_(0.5));
    REQUIRE(lines.size() > 280);
    // A new spoke starts wherever the gap doubles, so the gap never exceeds twice the spacing.
    for (double r : {20.5, 30., 39., 41., 51.})
        CHECK(largest_gap(lines, r) <= 2. * spacing + 1e-3);
    // Straight spokes point away from the center.
    for (const Polyline &pl : lines) {
        const Vec2d a = pl.first_point().cast<double>(), b = pl.last_point().cast<double>();
        CHECK(std::abs(a.x() * b.y() - a.y() * b.x()) <= 1e-3 * a.norm() * b.norm() + scale_(0.01) * b.norm());
    }
}

TEST_CASE("Turbine spokes keep a constant angle to the radius", "[RadialFill]")
{
    const Polylines lines = FillRadial::spokes(Point(0, 0), scale_(20.), scale_(52.), scale_(0.45), 40., scale_(0.5));
    REQUIRE(!lines.empty());
    const Polyline &pl = lines.front();
    for (size_t i = 1; i + 1 < pl.size(); i += 7) {
        const Vec2d p = pl.points[i].cast<double>(), d = (pl.points[i + 1] - pl.points[i]).cast<double>();
        const double angle = std::acos(std::clamp(p.dot(d) / (p.norm() * d.norm()), -1., 1.)) * 180. / PI;
        CHECK(std::abs(angle - 40.) < 2.);
    }
}

TEST_CASE("A radial top surface fills a ring with spokes running alternately out and in", "[RadialFill]")
{
    std::unique_ptr<Fill> filler(Fill::new_from_type("radial"));
    REQUIRE(filler);
    filler->set_bounding_box(BoundingBox(Point(scale_(-52.), scale_(-52.)), Point(scale_(52.), scale_(52.))));
    filler->spacing = 0.45;
    filler->angle   = 0.f;
    ExPolygon ring;
    ring.contour = circle(52.);
    ring.holes.push_back(circle(20.));
    ring.holes.front().reverse();
    Surface    surface(stTop, ring);
    FillParams params;
    params.density = 1.f;
    const Polylines paths = filler->fill_surface(&surface, params);
    REQUIRE(paths.size() > 280);
    size_t outward = 0;
    for (const Polyline &pl : paths)
        outward += pl.last_point().cast<double>().norm() > pl.first_point().cast<double>().norm();
    CHECK(outward > paths.size() / 3);
    CHECK(outward < 2 * paths.size() / 3);
}
