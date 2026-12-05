#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "../GCodeReader.hpp"

namespace Slic3r {

class PrintConfig;

// Raises the nozzle temperature ahead of high-flow extrusions and lowers it on layers that print
// too quickly to cool, by inserting M104 lines into each layer's finished G-code.
//
// The temperature of each extrusion is
//     base + boost * q - reduce * (1 - q) - drop * max(1 - layer_time / short_layer_time, 0) + bonding_boost(...),
//     q = min(flow / max_flow, 1)
// where base is the last temperature the G-code itself set for the tool (M104/M109), flow is the
// move's volumetric flow and layer_time the layer's estimated time. Slow walls print cooler than base when
// `reduce` is set, fast infill hotter. The time of each move comes from a small motion planner (acceleration from
// M204 / SET_VELOCITY_LIMIT, junction speeds from the square corner velocity), so short moves that never reach their
// feed rate count with the flow they really have. Before each
// extrusion the time-weighted mean of that temperature over the next `lead` seconds of extrusion is
// requested, so the heater starts changing before the flow does. A new M104 is written only when the
// request moves by at least `step` degrees. The result is clamped to the filament's temperature range,
// widened to include base. The first layer is left alone.
//
// Regions with a zone_nozzle_temperature_offset (reinforced or foamed zones set by modifiers) are wrapped
// in zone markers by GCode; their extrusions add the offset to the temperature above, with or without
// the flow and layer time terms, and the look-ahead heats the nozzle before the zone starts.
//
// Layer bonding (bond > 0): two lines bond while their interface stays above the filament's glass (vitrification)
// temperature, so a layer that took long to print has let the one below cool too far. Each line is taken to cool
// towards the chamber as  T(t) = ambient + (T_nozzle - ambient) * exp(-t / tau);  the next layer lands after about
// one layer time, and the nozzle is raised just enough that the line below is still bond_margin above the glass
// temperature then, by at most `bond`. A simple lumped model of the thermal-history studies of interlayer
// bonding in FFF; tau is the filament's cooling time constant, set per material and fan.
//
// The filter follows the temperature the nozzle actually has: every M104 starts a linear change towards its target at
// the hotend's heating or cooling rate, and an M109 reaches its target at once. With a flow curve (a foaming filament
// calibrated at several temperatures), the E of every extrusion after the first layer is scaled by
// curve(modelled temperature) / curve(reference temperature), so the part keeps its size while the nozzle heats
// into a zone and cools out of it. The model also counts the zone passes printed mostly before the nozzle reached
// the zone's temperature, which are too short for the hotend.
class AdaptiveTemperature
{
public:
    struct Tool
    {
        bool   enabled          = false;
        double boost            = 0.;  // °C added at the maximum volumetric speed
        double drop             = 0.;  // °C removed on a layer printed in no time
        double bond             = 0.;  // max °C added for layer bonding, 0 = off
        double bond_tau         = 20.;  // s, cooling time constant of a printed line
        double glass            = 0.;  // °C, glass (vitrification) temperature, 0 = unknown
        double ambient          = 25.; // °C, chamber
        double reduce           = 0.;  // °C removed at no flow
        double lead             = 3.;  // s of upcoming extrusion averaged into each request
        double max_flow         = 0.;  // mm³/s
        double short_layer_time = 0.;  // s, below which the drop applies
        double filament_area    = 0.;  // mm²
        int    range_low        = 0;
        int    range_high       = 0;
        double heat_rate        = 2.;  // °C/s
        double cool_rate        = 2.;  // °C/s
        int    reference        = 0;   // °C at which the flow curve gives the calibrated flow
        std::vector<std::pair<double, double>> flow_curve; // (°C, flow) sorted by temperature, empty = off
    };

    // "210:100, 230:80" -> {{210, 1.0}, {230, 0.8}}; malformed pairs are skipped.
    static std::vector<std::pair<double, double>> parse_flow_curve(const std::string &text);
    // Piecewise linear, constant beyond the ends; 1 for an empty curve.
    static double flow_at(const std::vector<std::pair<double, double>> &curve, double temperature);

    // emit(temperature, tool) returns the G-code line(s) setting the nozzle temperature without waiting.
    AdaptiveTemperature(const PrintConfig &config, bool zones, std::function<std::string(int, int)> emit);
    AdaptiveTemperature(std::vector<Tool> tools, bool zones, bool relative_e, std::function<std::string(int, int)> emit);

    // Comment line starting (offset != 0) or ending (offset == 0) a temperature zone.
    static std::string zone_marker(int offset) { return ";ZONE_TEMP:" + std::to_string(offset) + "\n"; }

    // °C to add so the layer below is still bond_margin above `glass` when the next layer lands after `layer_time`.
    static double bonding_boost(double base, double layer_time, const Tool &t);
    static constexpr double bond_margin = 15.;

    bool        enabled() const;
    std::string process_layer(std::string gcode);

    // Zone passes printed mostly more than `zone_tolerance` °C away from the zone's temperature, and all zone passes.
    size_t cold_zone_passes() const { return m_cold_passes; }
    size_t zone_passes() const { return m_passes; }

    static constexpr int    step           = 2;
    static constexpr double zone_tolerance = 5.;

private:
    std::vector<Tool>                      m_tools;
    std::function<std::string(int, int)>   m_emit;
    bool                                   m_zones = false;
    int                                    m_zone  = 0;      // offset of the zone being printed
    GCodeReader                            m_reader;
    int                                    m_tool  = 0;
    std::vector<int>                       m_base;   // per tool, 0 = unknown
    std::vector<int>                       m_last;   // per tool, last requested temperature
    size_t                                 m_layer = 0;
    bool                                   m_relative_e = false;
    double                                 m_accel = 0.;     // mm/s² in force, 0 = moves at their feed rate
    double                                 m_scv   = 5.;     // square corner velocity, mm/s
    double                                 m_e_shift = 0.;   // absolute E: added to every E after a scaled extrusion
    std::vector<int>                       m_target; // per tool, temperature the heater works towards
    std::vector<double>                    m_temp;   // per tool, modelled nozzle temperature
    size_t                                 m_passes = 0, m_cold_passes = 0;

    const Tool &tool(int idx) const { return m_tools[std::min<size_t>(size_t(std::max(idx, 0)), m_tools.size() - 1)]; }
    void        set_tool(int idx);
    void        init_model();
    bool        scales_flow() const;
};

} // namespace Slic3r
