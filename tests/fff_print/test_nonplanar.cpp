#include <catch2/catch_all.hpp>

#include <cmath>
#include <memory>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "libslic3r/HotendModel.hpp"
#include "libslic3r/NonPlanar.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/TriangleMesh.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

TEST_CASE("Non-planar clearance angle comes from the nozzle shape", "[NonPlanar]")
{
    // E3D V6: the bottom corner of the hex limits the slope.
    const std::vector<Vec2d> v6 { {2.5, 1.5}, {4.04, 1.5}, {8., 5.} };
    // Every limit is kept NONPLANAR_ANGLE_MARGIN_DEG below the angle at which the toolhead just touches.
    const double m = NONPLANAR_ANGLE_MARGIN_DEG;
    CHECK_THAT(nozzle_clearance_angle_deg(v6, 2.5, 11.), WithinAbs(std::atan2(1.5, 4.04) * 180. / PI - m, 1e-9));
    // No usable point: the Belt toolhead clearance.
    CHECK_THAT(nozzle_clearance_angle_deg({}, 2.5, 11.), WithinAbs(std::atan2(2.5, 11.) * 180. / PI - m, 1e-9));
    CHECK_THAT(nozzle_clearance_angle_deg({ {0., 0.} }, 2.5, 11.), WithinAbs(std::atan2(2.5, 11.) * 180. / PI - m, 1e-9));
}

TEST_CASE("E3D V6 hotend model gives the clearance angle of its heater block", "[NonPlanar]")
{
    const std::vector<Vec2d> bare = hotend_profile(HotendModel::E3DV6);
    const std::vector<Vec2d> sock = hotend_profile(HotendModel::E3DV6Sock);
    REQUIRE_FALSE(bare.empty());
    const double a_bare = nozzle_clearance_angle_deg(bare, 2.5, 11.), a_sock = nozzle_clearance_angle_deg(sock, 2.5, 11.);
    // The far corner of the block (8, 15.5) mm at 5 mm limits the bare V6, the sock makes it larger and lower.
    // Geometric limit about 16.4°, kept NONPLANAR_ANGLE_MARGIN_DEG below it.
    CHECK(a_bare > 15. - NONPLANAR_ANGLE_MARGIN_DEG);
    CHECK(a_bare < 18. - NONPLANAR_ANGLE_MARGIN_DEG);
    CHECK(a_sock < a_bare);
    // Under the hex the model is 1.5 mm above the tip, under the block 5 mm, outside it nothing.
    CHECK_THAT(hotend_underside(HotendModel::E3DV6, Vec2d(3.5, 0.)), WithinAbs(1.5, 1e-9));
    CHECK_THAT(hotend_underside(HotendModel::E3DV6, Vec2d(0., 12.)), WithinAbs(5., 1e-9));
    CHECK(hotend_underside(HotendModel::E3DV6, Vec2d(0., -12.)) < 0.);
}
