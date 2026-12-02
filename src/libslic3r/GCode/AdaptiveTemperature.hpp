#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "../GCodeReader.hpp"

namespace Slic3r {

class PrintConfig;

// Raises the nozzle temperature ahead of high-flow extrusions and lowers it on layers that print
// too quickly to cool, by inserting M104 lines into each layer's finished G-code.
//
// The temperature of each extrusion is
//     base + boost * min(flow / max_flow, 1) - drop * max(1 - layer_time / short_layer_time, 0)
// where base is the last temperature the G-code itself set for the tool (M104/M109), flow is the
// move's volumetric flow and layer_time the layer's estimated time (without acceleration). Before each
// extrusion the time-weighted mean of that temperature over the next `lead` seconds of extrusion is
// requested, so the heater starts changing before the flow does. A new M104 is written only when the
// request moves by at least `step` degrees. The result is clamped to the filament's temperature range,
// widened to include base. The first layer is left alone.
//
// Regions with a zone_nozzle_temperature_offset (reinforced or foamed zones set by modifiers) are wrapped
// in zone markers by GCode; their extrusions add the offset to the temperature above, with or without
// the flow and layer time terms, and the look-ahead heats the nozzle before the zone starts.
class AdaptiveTemperature
{
public:
    struct Tool
    {
        bool   enabled          = false;
        double boost            = 0.;  // °C added at the maximum volumetric speed
        double drop             = 0.;  // °C removed on a layer printed in no time
        double lead             = 3.;  // s of upcoming extrusion averaged into each request
        double max_flow         = 0.;  // mm³/s
        double short_layer_time = 0.;  // s, below which the drop applies
        double filament_area    = 0.;  // mm²
        int    range_low        = 0;
        int    range_high       = 0;
    };

    // emit(temperature, tool) returns the G-code line(s) setting the nozzle temperature without waiting.
    AdaptiveTemperature(const PrintConfig &config, bool zones, std::function<std::string(int, int)> emit);
    AdaptiveTemperature(std::vector<Tool> tools, bool zones, bool relative_e, std::function<std::string(int, int)> emit);

    // Comment line starting (offset != 0) or ending (offset == 0) a temperature zone.
    static std::string zone_marker(int offset) { return ";ZONE_TEMP:" + std::to_string(offset) + "\n"; }

    bool        enabled() const;
    std::string process_layer(std::string gcode);

    static constexpr int step = 2;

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

    const Tool &tool(int idx) const { return m_tools[std::min<size_t>(size_t(std::max(idx, 0)), m_tools.size() - 1)]; }
    void        set_tool(int idx);
};

} // namespace Slic3r
