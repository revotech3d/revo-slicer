#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <string>

#include "libslic3r/GCode/MotorResonance.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"

#include "test_helpers.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

TEST_CASE("Motor resonance bands are read from text", "[MotorResonance]")
{
    const auto bands = MotorResonance::parse_bands("140-160; 60 - 75, bad, 90-80");
    REQUIRE(bands.size() == 2);
    CHECK(bands[0] == std::make_pair(60., 75.));
    CHECK(bands[1] == std::make_pair(140., 160.));
}

TEST_CASE("A move steps down below the band its motor would run in", "[MotorResonance]")
{
    const MotorResonance cartesian(MotorResonance::parse_bands("60-75"), false);
    // Along X the X motor runs at the toolhead speed: 70 mm/s is in the band, 60 mm/s is its lower edge.
    CHECK_THAT(cartesian.speed(70., 1., 0.), WithinAbs(60., 1e-9));
    CHECK_THAT(cartesian.speed(100., 1., 0.), WithinAbs(100., 1e-9));
    // At 45° each motor runs at 0.707 of the speed: 100 mm/s puts them at 70.7 mm/s, so the move drops to 60 / 0.707.
    CHECK_THAT(cartesian.speed(100., 1., 1.), WithinAbs(60. * std::sqrt(2.), 1e-6));

    const MotorResonance corexy(MotorResonance::parse_bands("60-75"), true);
    // On CoreXY a move along X turns both motors at the toolhead speed, a diagonal one turns one motor at 1.41 of it.
    CHECK_THAT(corexy.speed(70., 1., 0.), WithinAbs(60., 1e-9));
    CHECK_THAT(corexy.speed(50., 1., 1.), WithinAbs(60. / std::sqrt(2.), 1e-6));
}

TEST_CASE("A move falls through adjacent bands but never below half its speed", "[MotorResonance]")
{
    const MotorResonance bands(MotorResonance::parse_bands("50-62, 60-75"), false);
    CHECK_THAT(bands.speed(70., 1., 0.), WithinAbs(50., 1e-9));
    const MotorResonance wide(MotorResonance::parse_bands("20-200"), false);
    CHECK_THAT(wide.speed(100., 1., 0.), WithinAbs(100., 1e-9));
}

TEST_CASE("Outer walls slow down out of a motor resonance band", "[MotorResonance]")
{
    // A 20 mm cube printed with 100 mm/s outer walls; the motors resonate between 85 and 120 mm/s, so the axis-aligned
    // outer walls of a Cartesian printer run at 85 mm/s (F5100).
    auto slice = [](const std::string &bands) {
        DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
        config.set_deserialize_strict({
            {"layer_height", "0.2"},
            {"initial_layer_print_height", "0.2"},
            {"outer_wall_speed", "100"},
            {"motor_resonance_speeds", bands},
            {"motor_resonance_corexy", "0"},
            {"slow_down_for_layer_cooling", "0"},
            // The default volumetric limit would cap the walls far below 100 mm/s, out of the band anyway.
            {"filament_max_volumetric_speed", "40"},
        });
        return Test::slice({TriangleMesh(its_make_cube(20, 20, 2))}, config);
    };
    CHECK(slice("85-120").find(" F5100") != std::string::npos);
    CHECK(slice("").find(" F5100") == std::string::npos);
}
