#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/HalfHeightWalls.hpp"
#include "libslic3r/libslic3r.h"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

constexpr double layer_height = 0.2;
constexpr double mm3          = 0.05;

// Outer wall along x = `x` mm, from y = 0 to 10.
ExtrusionPath wall_at(double x)
{
    ExtrusionPath path(erExternalPerimeter, mm3, 0.45f, float(layer_height));
    path.polyline = Polyline3(Points3{Point3(coord_t(scale_(x)), coord_t(0), coord_t(0)),
                                      Point3(coord_t(scale_(x)), coord_t(scale_(10.)), coord_t(0))});
    return path;
}

Lines lines_at(double x)
{
    ExtrusionEntityCollection c;
    c.append(wall_at(x));
    return external_wall_lines(c);
}

} // namespace

TEST_CASE("Half-height walls split a sloped outer wall into two half beads", "[HalfHeightWalls]")
{
    // The wall leans outwards by 0.2 mm per layer.
    ExtrusionEntityCollection walls;
    walls.append(wall_at(10.));
    apply_half_height_walls(walls, lines_at(9.8), lines_at(10.2), layer_height);
    REQUIRE(walls.entities.size() == 1);
    const auto *pair = dynamic_cast<const ExtrusionEntityCollection *>(walls.entities.front());
    REQUIRE(pair);
    REQUIRE(pair->entities.size() == 2);
    CHECK(pair->no_sort);
    const auto &lower = *static_cast<const ExtrusionPath *>(pair->entities[0]);
    const auto &upper = *static_cast<const ExtrusionPath *>(pair->entities[1]);
    // Lower bead: half a layer down, a quarter of the way towards the wall below, flow halved by the generator.
    CHECK(lower.z_contoured);
    CHECK_THAT(unscale<double>(lower.polyline.points.front().z()), WithinAbs(-0.5 * layer_height, 1e-6));
    CHECK_THAT(unscale<double>(lower.polyline.points.front().x()), WithinAbs(9.95, 1e-6));
    CHECK_THAT(lower.mm3_per_mm, WithinAbs(mm3, 1e-12));
    // Upper bead: on the layer, a quarter of the way towards the wall above, half the flow.
    CHECK_FALSE(upper.z_contoured);
    CHECK_THAT(unscale<double>(upper.polyline.points.front().x()), WithinAbs(10.05, 1e-6));
    CHECK_THAT(upper.mm3_per_mm, WithinAbs(0.5 * mm3, 1e-12));
}

TEST_CASE("Half-height walls leave vertical walls whole", "[HalfHeightWalls]")
{
    ExtrusionEntityCollection walls;
    walls.append(wall_at(10.));
    apply_half_height_walls(walls, lines_at(10.), lines_at(10.), layer_height);
    REQUIRE(walls.entities.size() == 1);
    const auto *path = dynamic_cast<const ExtrusionPath *>(walls.entities.front());
    REQUIRE(path);
    CHECK_FALSE(path->z_contoured);
    CHECK_THAT(path->mm3_per_mm, WithinAbs(mm3, 1e-12));
}
