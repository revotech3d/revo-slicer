#include <catch2/catch_all.hpp>

#include <cmath>

#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Fill/StressAligned.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/Polygon.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

// Rectangle of length x width mm centred at (cx, cy), rotated by angle.
Polygon rectangle(double length, double width, double angle, double cx = 50., double cy = 20.)
{
    Polygon poly;
    for (const Vec2d &c : {Vec2d(-0.5, -0.5), Vec2d(0.5, -0.5), Vec2d(0.5, 0.5), Vec2d(-0.5, 0.5)}) {
        const Vec2d p(c.x() * length, c.y() * width);
        const Vec2d r(p.x() * std::cos(angle) - p.y() * std::sin(angle) + cx, p.x() * std::sin(angle) + p.y() * std::cos(angle) + cy);
        poly.points.emplace_back(scaled(r));
    }
    return poly;
}

} // namespace

TEST_CASE("The infill axis follows the long side of a slender part", "[StressAligned]")
{
    for (double deg : {0., 30., 75., 120., 165.}) {
        const double angle = principal_axis_angle(ExPolygon(rectangle(40., 5., deg * PI / 180.)));
        CHECK_THAT(angle, WithinAbs(deg * PI / 180., 1e-6));
    }
    // Rounded to 15 degrees, so a slightly different outline on the next layer keeps the same angle.
    CHECK_THAT(principal_axis_angle(ExPolygon(rectangle(40., 5., 32. * PI / 180.))), WithinAbs(30. * PI / 180., 1e-6));
}

TEST_CASE("A compact part has no infill axis", "[StressAligned]")
{
    CHECK(principal_axis_angle(ExPolygon(rectangle(20., 20., 0.3))) < 0.);
    CHECK(principal_axis_angle(ExPolygon(rectangle(20., 12., 0.3))) < 0.);
}

TEST_CASE("A slender frame keeps the axis of its outline", "[StressAligned]")
{
    // The holes are clockwise and subtract from the moments: a 60 x 10 frame around a 56 x 6 slot is still a long bar.
    ExPolygon frame(rectangle(60., 10., 0.5));
    Polygon   slot = rectangle(56., 6., 0.5);
    slot.reverse();
    frame.holes.push_back(slot);
    CHECK_THAT(principal_axis_angle(frame), WithinAbs(30. * PI / 180., 1e-6));
}
