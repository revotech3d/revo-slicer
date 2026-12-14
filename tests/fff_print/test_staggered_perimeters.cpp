#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/StaggeredPerimeters.hpp"
#include "libslic3r/libslic3r.h"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

constexpr double layer_height = 0.2;
constexpr double mm3          = 0.05;

// Two walls of one island, the odd one (inset 1) first and the even one (inset 2) second,
// so the test also sees the odd wall moved behind the even one.
ExtrusionEntityCollection island()
{
    ExtrusionEntityCollection walls;
    for (int inset : {1, 2}) {
        ExtrusionPath path(erPerimeter, mm3, 0.45f, float(layer_height));
        const coord_t ten = scale_(10.);
        path.polyline   = Polyline3(Points3{Point3(coord_t(0), coord_t(0), coord_t(0)), Point3(ten, coord_t(0), coord_t(0)), Point3(ten, ten, coord_t(0))});
        ExtrusionMultiPath multi(path);
        multi.inset_idx = inset;
        walls.append(multi);
    }
    return walls;
}

const ExtrusionMultiPath &wall(const ExtrusionEntityCollection &walls, int inset)
{
    for (const ExtrusionEntity *e : walls.entities)
        if (e->inset_idx == inset)
            return *static_cast<const ExtrusionMultiPath *>(e);
    throw std::runtime_error("no wall");
}

} // namespace

TEST_CASE("Staggered walls leave the first layer flat", "[StaggeredPerimeters]")
{
    ExtrusionEntityCollection walls = island();
    apply_staggered_perimeters(walls, 0, 10, layer_height);
    const ExtrusionPath &odd = wall(walls, 1).paths.front();
    CHECK_FALSE(odd.z_contoured);
    CHECK_THAT(odd.mm3_per_mm, WithinAbs(mm3, 1e-12));
}

TEST_CASE("Staggered walls raise every odd wall by half a layer and print it after the even ones", "[StaggeredPerimeters]")
{
    // Layer 1 starts on the flat first layer: 1.5 layers of material. A middle layer sits on the raised wall below: 1 layer.
    for (auto [layer, volume] : {std::pair<size_t, double>{1, 1.5}, {5, 1.}}) {
        CAPTURE(layer);
        ExtrusionEntityCollection walls = island();
        apply_staggered_perimeters(walls, layer, 10, layer_height);
        const ExtrusionPath &odd  = wall(walls, 1).paths.front();
        const ExtrusionPath &even = wall(walls, 2).paths.front();
        CHECK(odd.z_contoured);
        for (const Point3 &p : odd.polyline.points)
            CHECK_THAT(unscaled(p.z()), WithinAbs(0.5 * layer_height, 1e-6));
        // The generator multiplies a contoured path's flow by (h + dz) / h.
        CHECK_THAT(odd.mm3_per_mm * 1.5, WithinAbs(volume * mm3, 1e-9));
        CHECK_FALSE(even.z_contoured);
        CHECK_THAT(even.mm3_per_mm, WithinAbs(mm3, 1e-12));
        CHECK(walls.entities.back()->inset_idx == 1);
    }
}

TEST_CASE("Staggered walls fill the half layer under the top on the last layer", "[StaggeredPerimeters]")
{
    ExtrusionEntityCollection walls = island();
    apply_staggered_perimeters(walls, 9, 10, layer_height);
    const ExtrusionPath &odd = wall(walls, 1).paths.front();
    CHECK_FALSE(odd.z_contoured);
    CHECK_THAT(odd.mm3_per_mm, WithinAbs(0.5 * mm3, 1e-12));
}

TEST_CASE("Interlocking walls scale the flow of the inner walls and leave their height alone", "[StaggeredPerimeters]")
{
    ExtrusionEntityCollection walls = island();
    apply_interlocking_flow(walls, 1.06);
    for (int inset : {1, 2}) {
        CAPTURE(inset);
        const ExtrusionPath &path = wall(walls, inset).paths.front();
        CHECK_FALSE(path.z_contoured);
        CHECK_THAT(path.mm3_per_mm, WithinAbs(mm3 * 1.06, 1e-12));
    }
}
