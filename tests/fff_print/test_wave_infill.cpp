#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/ExtrusionEntity.hpp"
#include "libslic3r/ExtrusionEntityCollection.hpp"
#include "libslic3r/WaveInfill.hpp"
#include "libslic3r/libslic3r.h"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

constexpr double h = 0.2, amplitude = 0.1, wavelength = 6., mm3 = 0.05;

// One 20 mm infill line along x at y = 0.
ExtrusionEntityCollection infill_line()
{
    ExtrusionEntityCollection fills;
    ExtrusionPath             path(erInternalInfill, mm3, 0.45f, float(h));
    path.polyline = Polyline3(Points3{Point3(coord_t(0), coord_t(0), coord_t(0)), Point3(coord_t(scale_(20.)), coord_t(0), coord_t(0))});
    fills.append(path);
    return fills;
}

ExPolygons square(double size) { return {ExPolygon(Polygon::new_scale({{-1., -1.}, {size, -1.}, {size, size}, {-1., size}}))}; }

const ExtrusionMultiPath &only_multipath(const ExtrusionEntityCollection &fills)
{
    REQUIRE(fills.entities.size() == 1);
    auto *multi = dynamic_cast<const ExtrusionMultiPath *>(fills.entities.front());
    REQUIRE(multi != nullptr);
    return *multi;
}

} // namespace

TEST_CASE("Wave infill raises the odd layer by the wave inside the area", "[WaveInfill]")
{
    ExtrusionEntityCollection fills = infill_line();
    apply_wave_infill(fills, true, square(25.), h, amplitude, wavelength);
    const ExtrusionPath &path = only_multipath(fills).paths.front();
    CHECK(path.z_contoured);
    for (const Point3 &p : path.polyline.points) {
        const double x = unscale<double>(p.x());
        CHECK_THAT(unscale<double>(p.z()), WithinAbs(wave_infill_dz(x, 0., amplitude, wavelength), 1e-5));
        CHECK(unscale<double>(p.z()) <= amplitude + 1e-6);
    }
}

TEST_CASE("Wave infill fills the troughs on the even layer by scaling the flow", "[WaveInfill]")
{
    ExtrusionEntityCollection fills = infill_line();
    apply_wave_infill(fills, false, square(25.), h, amplitude, wavelength);
    const ExtrusionMultiPath &multi = only_multipath(fills);
    REQUIRE(multi.paths.size() == 20);
    for (const ExtrusionPath &piece : multi.paths) {
        CHECK_FALSE(piece.z_contoured);
        const double x  = 0.5 * unscale<double>(piece.polyline.points.front().x() + piece.polyline.points.back().x());
        const double dz = wave_infill_dz(x, 0., amplitude, wavelength);
        CHECK_THAT(piece.mm3_per_mm, WithinAbs(mm3 * (h - dz) / h, 1e-9));
    }
}

TEST_CASE("Wave infill leaves the infill outside the area flat", "[WaveInfill]")
{
    ExtrusionEntityCollection fills = infill_line();
    // The area covers x < 9 only.
    apply_wave_infill(fills, true, square(9.), h, amplitude, wavelength);
    for (const Point3 &p : only_multipath(fills).paths.front().polyline.points)
        if (unscale<double>(p.x()) > 9.5)
            CHECK(p.z() == 0);
}
