#include "AdaptiveTemperature.hpp"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <utility>

#include "../PrintConfig.hpp"
#include "../libslic3r.h"

namespace Slic3r {

AdaptiveTemperature::AdaptiveTemperature(const PrintConfig &config, bool zones, std::function<std::string(int, int)> emit)
    : m_emit(std::move(emit)), m_zones(zones)
{
    const size_t n = std::max<size_t>(1, config.filament_diameter.size());
    for (size_t i = 0; i < n; ++i) {
        Tool t;
        t.enabled          = config.adaptive_nozzle_temperature.get_at(i);
        t.boost            = config.adaptive_nozzle_temperature_boost.get_at(i);
        t.drop             = config.adaptive_nozzle_temperature_drop.get_at(i);
        t.lead             = config.adaptive_nozzle_temperature_lead.get_at(i);
        t.max_flow         = config.filament_max_volumetric_speed.get_at(i);
        t.short_layer_time = config.slow_down_layer_time.get_at(i);
        const double d     = config.filament_diameter.get_at(i);
        t.filament_area    = M_PI * d * d / 4.;
        t.range_low        = config.nozzle_temperature_range_low.get_at(i);
        t.range_high       = config.nozzle_temperature_range_high.get_at(i);
        m_tools.push_back(t);
    }
    m_reader.apply_config(config);
    // Start from the configured temperature: a print whose first layer runs at the same temperature never sets it
    // again in the layers, and a zone needs a base to add its offset to.
    m_base.assign(m_tools.size(), 0);
    m_last.assign(m_tools.size(), 0);
    for (size_t i = 0; i < m_tools.size(); ++i)
        m_base[i] = m_last[i] = config.nozzle_temperature.get_at(i);
}

AdaptiveTemperature::AdaptiveTemperature(std::vector<Tool> tools, bool zones, bool relative_e, std::function<std::string(int, int)> emit)
    : m_tools(std::move(tools)), m_emit(std::move(emit)), m_zones(zones)
{
    if (m_tools.empty())
        m_tools.emplace_back();
    GCodeConfig config;
    config.use_relative_e_distances.value = relative_e;
    m_reader.apply_config(config);
    m_base.assign(m_tools.size(), 0);
    m_last.assign(m_tools.size(), 0);
}

bool AdaptiveTemperature::enabled() const
{
    return m_zones || std::any_of(m_tools.begin(), m_tools.end(), [](const Tool &t) { return t.enabled && (t.boost > 0. || t.drop > 0.); });
}

void AdaptiveTemperature::set_tool(int idx)
{
    m_tool = std::clamp(idx, 0, int(m_tools.size()) - 1);
}

namespace {

// Length of a G2/G3 arc from the reader's position, or of the straight move for G1/G0.
double move_length(const GCodeReader &reader, const GCodeReader::GCodeLine &line, bool arc, bool ccw)
{
    const double dx = line.dist_X(reader), dy = line.dist_Y(reader), dz = line.dist_Z(reader);
    float i = 0.f, j = 0.f;
    const bool has_i = arc && line.has_value('I', i);
    const bool has_j = arc && line.has_value('J', j);
    if (!has_i && !has_j)
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    const double cx = reader.x() + i, cy = reader.y() + j;
    const double r  = std::hypot(i, j);
    const double a0 = std::atan2(reader.y() - cy, reader.x() - cx);
    const double a1 = std::atan2(reader.y() + dy - cy, reader.x() + dx - cx);
    double sweep = ccw ? a1 - a0 : a0 - a1;
    while (sweep <= 0.)
        sweep += 2. * M_PI;
    return std::hypot(r * sweep, dz);
}

// "T3" -> 3, anything else -> -1.
int tool_change(const std::string &raw)
{
    size_t p = 0;
    while (p < raw.size() && std::isspace((unsigned char) raw[p]))
        ++p;
    if (p + 1 >= raw.size() || raw[p] != 'T' || !std::isdigit((unsigned char) raw[p + 1]))
        return -1;
    size_t q = p + 1;
    while (q < raw.size() && std::isdigit((unsigned char) raw[q]))
        ++q;
    if (q < raw.size() && !std::isspace((unsigned char) raw[q]) && raw[q] != ';')
        return -1;
    return std::atoi(raw.c_str() + p + 1);
}

} // namespace

std::string AdaptiveTemperature::process_layer(std::string gcode)
{
    struct Rec
    {
        std::string raw;
        double      dur      = 0.;
        double      flow     = 0.; // mm³/s, > 0 for extrusions
        int         tool     = 0;
        int         base     = 0;  // base temperature of the tool at this line
        int         set_temp = -1; // temperature this line sets, -1 if none
        int         set_tool = 0;
        int         zone     = 0;  // zone temperature offset at this line
    };
    std::vector<Rec> recs;
    double           layer_time = 0.;

    m_reader.parse_buffer(gcode, [&](GCodeReader &reader, const GCodeReader::GCodeLine &line) {
        Rec r;
        r.raw  = line.raw();
        const std::string cmd = GCodeReader::GCodeLine::extract_cmd(r.raw);
        static constexpr char zone_tag[] = ";ZONE_TEMP:";
        if (r.raw.compare(0, sizeof(zone_tag) - 1, zone_tag) == 0)
            m_zone = std::atoi(r.raw.c_str() + sizeof(zone_tag) - 1);
        else if (const int t = tool_change(r.raw); t >= 0)
            set_tool(t);
        else if (cmd == "M104" || cmd == "M109") {
            float s = 0.f, t = 0.f;
            if (line.has_value('S', s)) {
                const int idx = line.has_value('T', t) ? std::clamp(int(t), 0, int(m_tools.size()) - 1) : m_tool;
                m_base[idx] = int(std::lround(s));
                r.set_temp  = m_base[idx];
                r.set_tool  = idx;
            }
        } else if (cmd == "G0" || cmd == "G1" || cmd == "G2" || cmd == "G3") {
            const double len   = move_length(reader, line, cmd == "G2" || cmd == "G3", cmd == "G3");
            const double de    = line.dist_E(reader);
            const double speed = line.new_F(reader) / 60.;
            if (speed > 0.) {
                r.dur = (len > 0. ? len : std::abs(de)) / speed;
                if (len > 0. && de > 0. && r.dur > 0.)
                    r.flow = de * tool(m_tool).filament_area / r.dur;
            }
        }
        r.tool = m_tool;
        r.base = m_base[m_tool];
        r.zone = m_zone;
        layer_time += r.dur;
        recs.push_back(std::move(r));
    });

    if (m_layer++ == 0 || recs.empty()) {
        // First layer: only track the temperatures it sets.
        for (const Rec &r : recs)
            if (r.set_temp >= 0)
                m_last[r.set_tool] = r.set_temp;
        return gcode;
    }

    // Temperature each extrusion wants, NaN where nothing is adapted.
    const double     nan = std::numeric_limits<double>::quiet_NaN();
    std::vector<double> want(recs.size(), nan);
    for (size_t i = 0; i < recs.size(); ++i) {
        const Rec  &r = recs[i];
        const Tool &t = tool(r.tool);
        if (r.flow <= 0. || r.base <= 0 || (!t.enabled && !m_zones))
            continue;
        want[i] = r.base + r.zone;
        if (t.enabled) {
            const double q    = t.max_flow > 0. ? std::min(r.flow / t.max_flow, 1.) : 0.;
            const double fast = t.short_layer_time > 0. ? std::max(1. - layer_time / t.short_layer_time, 0.) : 0.;
            want[i] += t.boost * q - t.drop * fast;
        }
    }

    std::string out;
    out.reserve(gcode.size() + gcode.size() / 50);
    for (size_t i = 0; i < recs.size(); ++i) {
        const Rec &r = recs[i];
        if (!std::isnan(want[i])) {
            // Time-weighted mean over the next `lead` seconds of extrusion of the same tool. A zone is not averaged:
            // the nozzle takes the hottest zone offset within the window, so it reaches the zone's temperature as the
            // zone starts and keeps it to the zone's end, however short the zone is in this layer.
            const Tool &t    = tool(r.tool);
            double      span = 0., sum = 0.;
            int         zone = std::numeric_limits<int>::min();
            for (size_t j = i; j < recs.size() && span < t.lead; ++j) {
                if (recs[j].tool != r.tool || recs[j].set_temp >= 0)
                    break;
                if (std::isnan(want[j]))
                    continue;
                const double d = std::min(recs[j].dur, t.lead - span);
                span += d;
                sum += (want[j] - recs[j].zone) * d;
                zone = std::max(zone, recs[j].zone);
            }
            if (span > 0.) {
                sum += double(zone) * span;
                int lo = r.base, hi = r.base;
                if (t.range_low > 0)
                    lo = std::min(t.range_low, r.base);
                if (t.range_high > 0)
                    hi = std::max(t.range_high, r.base);
                const int temp = std::clamp(int(std::lround(sum / span)), lo, hi);
                if (std::abs(temp - m_last[r.tool]) >= step) {
                    out += m_emit(temp, r.tool);
                    m_last[r.tool] = temp;
                }
            }
        }
        out += r.raw;
        out += '\n';
        if (r.set_temp >= 0)
            m_last[r.set_tool] = r.set_temp;
    }
    return out;
}

} // namespace Slic3r
