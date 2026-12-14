#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>

#include "libslic3r/AutoSplit.hpp"
#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/TriangleMesh.hpp"

using namespace Slic3r;

TEST_CASE("A model that fits the bed is not cut", "[AutoSplit]")
{
    const indexed_triangle_set box = its_make_cube(100., 100., 100.);
    REQUIRE(auto_split_plan(box, {}).parts() == 1);
}

TEST_CASE("A long bar is cut into the fewest parts that fit, and every part fits", "[AutoSplit]")
{
    const indexed_triangle_set bar = its_make_cube(800., 60., 40.);
    AutoSplitParams p;
    p.limit = {350., 350., 300.};
    const AutoSplitPlan plan = auto_split_plan(bar, p);
    CHECK(plan.cuts[0].size() == 2);
    CHECK(plan.cuts[1].empty());
    const std::vector<indexed_triangle_set> parts = auto_split(bar, plan).parts;
    REQUIRE(parts.size() == 3);
    double volume = 0.;
    for (const indexed_triangle_set &part : parts) {
        const BoundingBoxf3 bb = bounding_box(part);
        CHECK(bb.size().x() <= 350. + 1e-3);
        volume += its_volume(part);
    }
    CHECK_THAT(volume, Catch::Matchers::WithinRel(800. * 60. * 40., 1e-4));
}

TEST_CASE("A cut moves off a thin rod to the solid part next to it", "[AutoSplit]")
{
    // A 600 mm block with a 4x4 mm rod bridging x = 260..340, where the even split (300) would fall.
    indexed_triangle_set m = its_make_cube(260., 80., 80.);
    indexed_triangle_set right = its_make_cube(260., 80., 80.);
    its_translate(right, Vec3f(340.f, 0.f, 0.f));
    indexed_triangle_set rod = its_make_cube(84., 4., 4.);
    its_translate(rod, Vec3f(258.f, 38.f, 38.f));
    its_merge(m, right);
    its_merge(m, rod);
    AutoSplitParams p;
    p.limit = {350., 350., 300.};
    const AutoSplitPlan plan = auto_split_plan(m, p);
    REQUIRE(plan.cuts[0].size() == 1);
    const double c = plan.cuts[0].front();
    INFO("cut at " << c);
    CHECK((c < 258. || c > 342.));
    CHECK(c >= 600. - 350. - 1e-6);
    CHECK(c <= 350. + 1e-6);
}

TEST_CASE("Magnet joints make matching holes on both sides of a cut", "[AutoSplit]")
{
    const indexed_triangle_set bar = its_make_cube(500., 80., 40.);
    AutoSplitParams p;
    p.limit = {350., 350., 300.};
    AutoSplitJoints j;
    j.type = SplitJoint::Magnet;
    const AutoSplitResult res = auto_split(bar, auto_split_plan(bar, p), j);
    REQUIRE(res.parts.size() == 2);
    CHECK(res.joints == 2); // one long face: two magnets
    const double hole = M_PI * std::pow((j.diameter + j.clearance) / 2., 2) * (j.depth + j.clearance);
    for (const indexed_triangle_set &part : res.parts)
        CHECK_THAT(its_volume(part), Catch::Matchers::WithinAbs(250. * 80. * 40. - 2. * hole, 0.02 * hole * 2.));
    CHECK(res.dowels.empty());
}
