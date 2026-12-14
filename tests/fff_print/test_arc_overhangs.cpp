#include <catch2/catch_test_macros.hpp>

#include "libslic3r/ArcOverhangs.hpp"
#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/libslic3r.h"

using namespace Slic3r;

namespace {

ExPolygon rect(double x0, double y0, double x1, double y1) { return ExPolygon(Polygon::new_scale({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}})); }

} // namespace

TEST_CASE("Arc overhangs fill a shelf sticking out of the layer below with arcs grown from its edge", "[ArcOverhangs]")
{
    // The layer below is a 10 x 10 mm square; the overhang is a 10 x 10 mm shelf to its right.
    const ExPolygons  below    = {rect(0., 0., 10., 10.)};
    const ExPolygon   overhang = rect(10., 0., 20., 10.);
    const coord_t     spacing  = scaled<coord_t>(0.45);
    const ArcOverhang result   = arc_overhang(overhang, below, spacing);

    REQUIRE(result.arcs.size() > 10);
    // Every arc lies in the overhang.
    for (const Polyline &arc : result.arcs)
        CHECK(diff_pl(Polylines{arc}, offset(overhang, float(spacing))).empty());
    // The arcs fill most of the shelf.
    CHECK(area(result.covered) > 0.8 * overhang.area());
    // They start at the supported edge (x = 10) and grow outwards.
    const BoundingBox first = get_extents(result.arcs.front());
    CHECK(unscale<double>(first.min.x()) < 10.5);
    CHECK(unscale<double>(get_extents(result.arcs.back()).max.x()) > 15.);
}

TEST_CASE("Arc overhangs leave an island that touches nothing below", "[ArcOverhangs]")
{
    const ExPolygons below    = {rect(0., 0., 10., 10.)};
    const ExPolygon  floating = rect(30., 0., 40., 10.);
    CHECK(arc_overhang(floating, below, scaled<coord_t>(0.45)).arcs.empty());
}
