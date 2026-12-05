#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <string>
#include <vector>

#include "libslic3r/GCode/AdaptiveTemperature.hpp"
#include "libslic3r/GCodeReader.hpp"
#include "libslic3r/PrintConfig.hpp"

using namespace Slic3r;

namespace {

AdaptiveTemperature::Tool tool()
{
    AdaptiveTemperature::Tool t;
    t.enabled          = true;
    t.boost            = 20.;
    t.drop             = 10.;
    t.lead             = 2.;
    t.max_flow         = 20.;
    t.short_layer_time = 0.; // no layer time drop unless a test sets it
    t.filament_area    = 1.; // E in mm³ directly
    t.range_low        = 190;
    t.range_high       = 260;
    return t;
}

std::string emit(int temperature, int) { return "M104 S" + std::to_string(temperature) + "\n"; }

std::vector<int> temperatures(const std::string &gcode)
{
    std::vector<int> out;
    GCodeReader      reader;
    reader.parse_buffer(gcode, [&out](GCodeReader &, const GCodeReader::GCodeLine &line) {
        float s;
        if (line.cmd_is("M104") && line.has_value('S', s))
            out.push_back(int(s));
    });
    return out;
}

// A layer of 1 s moves at 10 mm/s extruding `flow` mm³/s each.
std::string layer(const std::vector<double> &flows, bool relative = true)
{
    std::string g = "G1 F600\n";
    double      x = 0., e = 0.;
    for (double f : flows) {
        x += 10.;
        e += f;
        g += "G1 X" + std::to_string(x) + " E" + std::to_string(relative ? f : e) + "\n";
    }
    return g;
}

std::vector<double> e_values(const std::string &gcode)
{
    std::vector<double> out;
    GCodeReader         reader;
    reader.parse_buffer(gcode, [&out](GCodeReader &, const GCodeReader::GCodeLine &line) {
        float e;
        if (line.cmd_is("G1") && line.has('X') && line.has_value('E', e))
            out.push_back(e);
    });
    return out;
}

// A foaming filament: full flow at 200 °C, half at 240 °C, heater at 10 °C/s, no flow or layer time terms.
AdaptiveTemperature::Tool foam_tool()
{
    auto t       = tool();
    t.enabled    = false;
    t.reference  = 200;
    t.heat_rate  = 10.;
    t.cool_rate  = 10.;
    t.flow_curve = AdaptiveTemperature::parse_flow_curve("240:50, 200:100");
    return t;
}

} // namespace

using Catch::Matchers::WithinAbs;

TEST_CASE("Adaptive temperature leaves the first layer alone and follows the flow on the next ones", "[AdaptiveTemperature]")
{
    AdaptiveTemperature at({tool()}, false, true, emit);
    REQUIRE(at.enabled());
    const std::string first = "M104 S210\n" + layer({20., 20.});
    CHECK(at.process_layer(first) == first);

    // Full flow: 210 + 20.
    const std::string out = at.process_layer(layer({20., 20., 20.}));
    CHECK(temperatures(out) == std::vector<int>{230});
    CHECK(out.find("M104 S230") < out.find("G1 X10"));
}

TEST_CASE("Adaptive temperature raises the nozzle ahead of a flow increase", "[AdaptiveTemperature]")
{
    AdaptiveTemperature at({tool()}, false, true, emit);
    at.process_layer("M104 S210\n");
    // Four seconds at no boost-worthy flow (0 mm³/s would not count as extrusion, so use a tiny one), then high flow.
    const std::string out = at.process_layer(layer({0.01, 0.01, 0.01, 20., 20., 20.}));
    const auto        t   = temperatures(out);
    REQUIRE(t.size() >= 2);
    // With a 2 s look-ahead the move one second before the high flow asks for the mean of 210 and 230.
    CHECK(t.front() == 220);
    CHECK(t.back() == 230);
    // The 220 request is written before the third move, i.e. ahead of the flow increase.
    CHECK(out.find("M104 S220") < out.find("G1 X30"));
}

TEST_CASE("Adaptive temperature writes nothing for changes below the step", "[AdaptiveTemperature]")
{
    AdaptiveTemperature at({tool()}, false, true, emit);
    at.process_layer("M104 S210\n");
    // 1 mm³/s -> +1 °C, below the 2 °C step.
    CHECK(temperatures(at.process_layer(layer({1., 1., 1.}))).empty());
}

TEST_CASE("Adaptive temperature cools layers shorter than the slow-down layer time", "[AdaptiveTemperature]")
{
    auto t             = tool();
    t.boost            = 0.;
    t.short_layer_time = 8.;
    AdaptiveTemperature at({t}, false, false, emit);
    at.process_layer("M104 S210\n");
    // Two seconds of layer out of eight: 210 - 10 * (1 - 2 / 8) = 202.5 -> 203 (rounded half away from zero).
    CHECK(temperatures(at.process_layer(layer({5., 5.}, false))) == std::vector<int>{203});
}

TEST_CASE("Adaptive temperature stays inside the filament temperature range", "[AdaptiveTemperature]")
{
    auto t       = tool();
    t.range_high = 220;
    AdaptiveTemperature at({t}, false, true, emit);
    at.process_layer("M104 S210\n");
    CHECK(temperatures(at.process_layer(layer({20., 20.}))) == std::vector<int>{220});
}

TEST_CASE("Adaptive temperature is off unless a filament enables it", "[AdaptiveTemperature]")
{
    PrintConfig config;
    AdaptiveTemperature at(config, false, emit);
    CHECK_FALSE(at.enabled());
}

TEST_CASE("Adaptive temperature heats a zone ahead of it and returns to the filament temperature after it", "[AdaptiveTemperature]")
{
    auto t    = tool();
    t.enabled = false; // zones work without the flow and layer time terms
    AdaptiveTemperature at({t}, true, true, emit);
    REQUIRE(at.enabled());
    at.process_layer("M104 S210\n");
    // Three seconds outside, three seconds in a +20 °C zone, three seconds outside again.
    const std::string out = at.process_layer(layer({5., 5., 5.}) + AdaptiveTemperature::zone_marker(20) + layer({5., 5., 5.}) +
                                             AdaptiveTemperature::zone_marker(0) + layer({5., 5., 5.}));
    const auto temps = temperatures(out);
    REQUIRE(temps.size() == 2);
    // The zone is not averaged away: 2 s ahead of it the nozzle goes straight to 230, keeps it to the zone's end
    // and only then returns to 210.
    CHECK(temps[0] == 230);
    CHECK(temps[1] == 210);
    CHECK(out.find("M104 S230") < out.find(";ZONE_TEMP:20"));
    CHECK(out.find("M104 S210", out.find("M104 S230")) > out.find(";ZONE_TEMP:0"));
}

TEST_CASE("Adaptive temperature reaches the full zone temperature in a short zone", "[AdaptiveTemperature]")
{
    auto t    = tool();
    t.enabled = false;
    AdaptiveTemperature at({t}, true, true, emit);
    at.process_layer("M104 S210\n");
    // A zone of a single one-second move, shorter than the 2 s look-ahead.
    const std::string out = at.process_layer(layer({5., 5., 5.}) + AdaptiveTemperature::zone_marker(5) + layer({5.}) +
                                             AdaptiveTemperature::zone_marker(0) + layer({5., 5., 5.}));
    CHECK(out.find("M104 S215") != std::string::npos);
}

TEST_CASE("Adaptive temperature reads a flow curve and interpolates it", "[AdaptiveTemperature]")
{
    const auto curve = AdaptiveTemperature::parse_flow_curve("230:80; 210:100,bad, 250:65");
    REQUIRE(curve.size() == 3);
    CHECK(curve.front().first == 210.);
    CHECK_THAT(AdaptiveTemperature::flow_at(curve, 200.), WithinAbs(1.0, 1e-9));
    CHECK_THAT(AdaptiveTemperature::flow_at(curve, 220.), WithinAbs(0.9, 1e-9));
    CHECK_THAT(AdaptiveTemperature::flow_at(curve, 260.), WithinAbs(0.65, 1e-9));
    CHECK_THAT(AdaptiveTemperature::flow_at({}, 230.), WithinAbs(1.0, 1e-9));
}

TEST_CASE("Adaptive temperature scales the flow by the temperature the nozzle has while it heats", "[AdaptiveTemperature]")
{
    const bool relative = GENERATE(true, false);
    AdaptiveTemperature at({foam_tool()}, false, relative, emit);
    REQUIRE(at.enabled());
    at.process_layer("M109 S200\n");
    // Heating from 200 to 240 at 10 °C/s over four 1 s moves: mean temperatures 205, 215, 225, 235,
    // flows 1 - 0.5 * (T - 200) / 40 of the flow at 200 °C.
    const std::string out = at.process_layer("M104 S240\n" + layer({1., 1., 1., 1.}, relative));
    const std::vector<double> flows{0.9375, 0.8125, 0.6875, 0.5625};
    const auto                e = e_values(out);
    REQUIRE(e.size() == flows.size());
    double sum = 0.;
    for (size_t i = 0; i < flows.size(); ++i) {
        sum += flows[i];
        CHECK_THAT(e[i], WithinAbs(relative ? flows[i] : sum, 1e-4));
    }
}

TEST_CASE("Adaptive temperature keeps absolute E consistent after a scaled extrusion", "[AdaptiveTemperature]")
{
    AdaptiveTemperature at({foam_tool()}, false, false, emit);
    at.process_layer("M109 S200\n");
    const std::string out = at.process_layer("M104 S240\nG1 F600\nG1 X10 E1\nG1 E0.2\nG92 E0\nG1 X20 E1\n");
    // 1 s at a mean of 205 °C extrudes 0.9375; the retraction keeps its length, and after G92 the shift is gone.
    CHECK(out.find("G1 E0.13750") != std::string::npos);
    const auto e = e_values(out);
    REQUIRE(e.size() == 2);
    // The 0.08 s retraction heats the nozzle on to 210.8 °C, so the second move runs from 210.8 to 220.8 °C, mean 215.8.
    CHECK_THAT(e[1], WithinAbs(1. - 0.5 * 15.8 / 40., 1e-4));
}

TEST_CASE("Adaptive temperature counts zone passes too short for the heater", "[AdaptiveTemperature]")
{
    auto t      = tool();
    t.enabled   = false;
    t.reference = 210;
    const double rate = GENERATE(1., 50.);
    t.heat_rate = t.cool_rate = rate;
    AdaptiveTemperature at({t}, true, true, emit);
    at.process_layer("M109 S210\n");
    // A 3 s pass in a +30 °C zone: at 1 °C/s the nozzle never gets near 240 °C, at 50 °C/s it does at once.
    at.process_layer(layer({5., 5., 5.}) + AdaptiveTemperature::zone_marker(30) + layer({5., 5., 5.}) +
                     AdaptiveTemperature::zone_marker(0) + layer({5., 5., 5.}));
    CHECK(at.zone_passes() == 1);
    CHECK(at.cold_zone_passes() == (rate < 10. ? 1u : 0u));
}

TEST_CASE("Adaptive temperature cools slow extrusions below the filament temperature", "[AdaptiveTemperature]")
{
    auto t   = tool();
    t.reduce = 10.;
    // Almost no flow: 210 - 10. Full flow: 210 + 20, the ends of one straight line.
    auto run = [&t](const std::vector<double> &flows) {
        AdaptiveTemperature at({t}, false, true, emit);
        at.process_layer("M104 S210\n");
        return temperatures(at.process_layer(layer(flows)));
    };
    CHECK(run({0.01, 0.01, 0.01, 0.01}) == std::vector<int>{200});
    CHECK(run({20., 20., 20., 20.}) == std::vector<int>{230});
}

TEST_CASE("Adaptive temperature counts short moves with the flow their acceleration lets them reach", "[AdaptiveTemperature]")
{
    // 1 mm zigzag moves at a nominal 100 mm/s and the maximum flow. Reversing at every end, at 1000 mm/s² a move
    // peaks at sqrt(1000 * 1) = 31.6 mm/s and takes 0.063 s instead of 0.01 s, so it runs at 16 % of the flow.
    std::string zigzag = "G1 F6000\n";
    for (int i = 0; i < 60; ++i)
        zigzag += std::string(i % 2 == 0 ? "G1 X1" : "G1 X0") + " E0.2\n";
    auto run = [&](const std::string &accel) {
        AdaptiveTemperature at({tool()}, false, true, emit);
        at.process_layer("M104 S210\n");
        return temperatures(at.process_layer(accel + zigzag));
    };
    CHECK(run("") == std::vector<int>{230});
    const auto slow = run("M204 S1000\n");
    REQUIRE(slow.size() == 1);
    CHECK(slow.front() >= 212);
    CHECK(slow.front() <= 214);
}

TEST_CASE("Layer bonding raises the nozzle only on layers long enough to cool the one below", "[AdaptiveTemperature]")
{
    AdaptiveTemperature::Tool t;
    t.bond = 20.; t.bond_tau = 8.; t.glass = 60.; t.ambient = 25.;
    // a short layer: the line below is still hot, nothing to add
    CHECK_THAT(AdaptiveTemperature::bonding_boost(220., 5., t), WithinAbs(0., 1e-9));
    // target 75 °C at the interface after 30 s: 25 + 50 * e^(30/8) = 2151 °C needed, clamped to the 20 °C limit
    CHECK_THAT(AdaptiveTemperature::bonding_boost(220., 30., t), WithinAbs(20., 1e-9));
    // in between: after 13 s the nozzle needs 25 + 50 * e^1.625 = 279 °C, 9 °C above a 270 °C base
    CHECK_THAT(AdaptiveTemperature::bonding_boost(270., 13., t), WithinAbs(25. + 50. * std::exp(13. / 8.) - 270., 1e-6));
    // off without a glass temperature or with the limit at 0
    t.glass = 0.;
    CHECK_THAT(AdaptiveTemperature::bonding_boost(220., 30., t), WithinAbs(0., 1e-9));
    t.glass = 60.; t.bond = 0.;
    CHECK_THAT(AdaptiveTemperature::bonding_boost(220., 30., t), WithinAbs(0., 1e-9));
}
