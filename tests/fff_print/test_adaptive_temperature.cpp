#include <catch2/catch_test_macros.hpp>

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

} // namespace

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
