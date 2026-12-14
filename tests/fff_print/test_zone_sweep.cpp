#include <catch2/catch_all.hpp>

#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/Polygon.hpp"
#include "libslic3r/ZoneSweep.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinRel;

namespace {

Polygon box(double x0, double y0, double x1, double y1)
{
    return Polygon({scaled(Vec2d(x0, y0)), scaled(Vec2d(x1, y0)), scaled(Vec2d(x1, y1)), scaled(Vec2d(x0, y1))});
}

double area_mm2(const ExPolygons &expolys)
{
    double a = 0.;
    for (const ExPolygon &e : expolys)
        a += e.area();
    return a * SCALING_FACTOR * SCALING_FACTOR;
}

} // namespace

TEST_CASE("A zone painted on one side reaches through the whole part", "[ZoneSweep]")
{
    // A 40 x 20 block; the zone is painted on 10 mm of its bottom side, and the segmentation gave it the strip up to
    // the middle of the block.
    const ExPolygons islands{ExPolygon(box(0., 0., 40., 20.))};
    const ExPolygons painted{ExPolygon(box(15., 0., 25., 10.))};
    const ExPolygons zone = zone_sweep_inward(islands, painted, scaled<double>(1000.));
    // The full 10 x 20 strip through the block, not wider.
    CHECK_THAT(area_mm2(zone), WithinRel(200., 0.03));
    CHECK(get_extents(zone).min.x() > scaled(14.));
    CHECK(get_extents(zone).max.x() < scaled(26.));
}

TEST_CASE("A zone depth limits the sweep", "[ZoneSweep]")
{
    const ExPolygons islands{ExPolygon(box(0., 0., 40., 20.))};
    const ExPolygons painted{ExPolygon(box(15., 0., 25., 10.))};
    CHECK_THAT(area_mm2(zone_sweep_inward(islands, painted, scaled<double>(4.))), WithinRel(40., 0.05));
}

TEST_CASE("A zone painted on a hole reaches into the material around it", "[ZoneSweep]")
{
    // A 40 x 40 block with a 10 x 10 hole; the zone covers the hole's left side.
    ExPolygon block(box(0., 0., 40., 40.));
    Polygon   hole = box(15., 15., 25., 25.);
    hole.reverse();
    block.holes.push_back(hole);
    const ExPolygons painted{ExPolygon(box(13., 15., 15., 25.))};
    const ExPolygons zone = zone_sweep_inward({block}, painted, scaled<double>(1000.));
    // From the hole leftwards to the outside: 15 x 10.
    CHECK_THAT(area_mm2(zone), WithinRel(150., 0.03));
    CHECK(get_extents(zone).max.x() <= scaled(15.) + SCALED_EPSILON);
}
