#include "AdaptiveTemperature.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <iterator>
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
        t.reduce           = config.adaptive_nozzle_temperature_reduce.get_at(i);
        t.lead             = config.adaptive_nozzle_temperature_lead.get_at(i);
        t.max_flow         = config.filament_max_volumetric_speed.get_at(i);
        t.short_layer_time = config.slow_down_layer_time.get_at(i);
        t.bond             = config.adaptive_nozzle_temperature_bonding.get_at(i);
        t.bond_tau         = config.adaptive_nozzle_temperature_cooling_time.get_at(i);
        t.glass            = config.temperature_vitrification.get_at(i);
        t.ambient          = std::max(25., double(config.chamber_temperature.get_at(i)));
        const double d     = config.filament_diameter.get_at(i);
        t.filament_area    = M_PI * d * d / 4.;
        t.range_low        = config.nozzle_temperature_range_low.get_at(i);
        t.range_high       = config.nozzle_temperature_range_high.get_at(i);
        t.reference        = config.nozzle_temperature.get_at(i);
        t.flow_curve       = parse_flow_curve(config.adaptive_nozzle_temperature_flow.get_at(i));
        // The hotend rates are per extruder; filaments map onto extruders, so take the first one where they differ.
        const auto rate = [](const ConfigOptionFloatsNullable &opt) {
            return opt.values.empty() || opt.is_nil(0) || opt.get_at(0) <= 0. ? 2. : opt.get_at(0);
        };
        t.heat_rate = rate(config.hotend_heating_rate);
        t.cool_rate = rate(config.hotend_cooling_rate);
        m_tools.push_back(t);
    }
    m_reader.apply_config(config);
    m_relative_e = config.use_relative_e_distances.value;
    // Until the G-code sets an acceleration (M204, SET_VELOCITY_LIMIT), moves accelerate at the machine limit.
    if (!config.machine_max_acceleration_extruding.values.empty())
        m_accel = std::max(0., config.machine_max_acceleration_extruding.get_at(0));
    // Start from the configured temperature: a print whose first layer runs at the same temperature never sets it
    // again in the layers, and a zone needs a base to add its offset to.
    m_base.assign(m_tools.size(), 0);
    m_last.assign(m_tools.size(), 0);
    for (size_t i = 0; i < m_tools.size(); ++i)
        m_base[i] = m_last[i] = config.nozzle_temperature.get_at(i);
    init_model();
}

double AdaptiveTemperature::bonding_boost(double base, double layer_time, const Tool &t)
{
    if (t.bond <= 0. || t.glass <= 0. || t.bond_tau <= 0. || layer_time <= 0. || base <= t.ambient)
        return 0.;
    const double target = t.glass + bond_margin;
    if (target <= t.ambient)
        return 0.;
    // nozzle temperature at which the line is at `target` after layer_time
    const double need = t.ambient + (target - t.ambient) * std::exp(std::min(layer_time / t.bond_tau, 20.));
    return std::clamp(need - base, 0., t.bond);
}

void AdaptiveTemperature::init_model()
{
    m_target = m_base;
    m_temp.assign(m_base.begin(), m_base.end());
}

AdaptiveTemperature::AdaptiveTemperature(std::vector<Tool> tools, bool zones, bool relative_e, std::function<std::string(int, int)> emit)
    : m_tools(std::move(tools)), m_emit(std::move(emit)), m_zones(zones)
{
    if (m_tools.empty())
        m_tools.emplace_back();
    GCodeConfig config;
    config.use_relative_e_distances.value = relative_e;
    m_reader.apply_config(config);
    m_relative_e = relative_e;
    m_base.assign(m_tools.size(), 0);
    m_last.assign(m_tools.size(), 0);
    for (size_t i = 0; i < m_tools.size(); ++i)
        m_base[i] = m_last[i] = m_tools[i].reference;
    init_model();
}

std::vector<std::pair<double, double>> AdaptiveTemperature::parse_flow_curve(const std::string &text)
{
    std::vector<std::pair<double, double>> curve;
    size_t                                 p = 0;
    while (p < text.size()) {
        size_t q = text.find_first_of(",;\n", p);
        if (q == std::string::npos)
            q = text.size();
        const std::string pair  = text.substr(p, q - p);
        const size_t      colon = pair.find(':');
        if (colon != std::string::npos) {
            char        *end_t = nullptr, *end_f = nullptr;
            const double t     = std::strtod(pair.c_str(), &end_t);
            const double f     = std::strtod(pair.c_str() + colon + 1, &end_f);
            if (end_t != pair.c_str() && end_f != pair.c_str() + colon + 1 && t > 0. && f > 0.)
                curve.emplace_back(t, f / 100.);
        }
        p = q + 1;
    }
    std::sort(curve.begin(), curve.end());
    return curve;
}

double AdaptiveTemperature::flow_at(const std::vector<std::pair<double, double>> &curve, double temperature)
{
    if (curve.empty())
        return 1.;
    if (temperature <= curve.front().first)
        return curve.front().second;
    if (temperature >= curve.back().first)
        return curve.back().second;
    auto hi = std::upper_bound(curve.begin(), curve.end(), temperature, [](double t, const auto &e) { return t < e.first; });
    auto lo = std::prev(hi);
    const double w = (temperature - lo->first) / (hi->first - lo->first);
    return lo->second + (hi->second - lo->second) * w;
}

bool AdaptiveTemperature::scales_flow() const
{
    return std::any_of(m_tools.begin(), m_tools.end(), [](const Tool &t) { return t.flow_curve.size() >= 2; });
}

bool AdaptiveTemperature::enabled() const
{
    return m_zones || scales_flow() ||
           std::any_of(m_tools.begin(), m_tools.end(), [](const Tool &t) { return t.enabled && (t.boost > 0. || t.drop > 0. || t.reduce > 0. || t.bond > 0.); });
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

// Position and length of the value of the E parameter of a move, {npos, 0} if there is none.
std::pair<size_t, size_t> find_e(const std::string &raw)
{
    const size_t end = std::min(raw.find(';'), raw.size());
    for (size_t p = 1; p < end; ++p) {
        if (raw[p] != 'E' || !std::isspace((unsigned char) raw[p - 1]))
            continue;
        size_t q = p + 1;
        while (q < end && !std::isspace((unsigned char) raw[q]))
            ++q;
        return {p + 1, q - p - 1};
    }
    return {std::string::npos, 0};
}

// Replaces the value of the E parameter of a move, keeping the rest of the line and its comment.
void replace_e(std::string &raw, double value)
{
    const auto [pos, len] = find_e(raw);
    if (pos == std::string::npos)
        return;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.5f", value);
    raw.replace(pos, len, buf);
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
        bool        wait     = false; // M109
        int         zone     = 0;  // zone temperature offset at this line
        bool        has_e    = false;
        double      e        = 0.; // E value as written
        double      de       = 0.; // E distance
        bool        reset_e  = false; // G92 E
        double      len      = 0.; // mm of XYZ motion
        double      speed    = 0.; // mm/s requested
        double      accel    = 0.; // mm/s² in force
        double      u[3]     = {0., 0., 0.}; // direction of the motion (an arc: of its chord)
        bool        stop     = false; // the toolhead stands still before this line (E-only move, dwell)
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
                r.wait      = cmd == "M109";
            }
        } else if (cmd == "G92") {
            r.reset_e = line.has('E');
        } else if (cmd == "M204") {
            float a = 0.f;
            if (line.has_value('P', a) || line.has_value('S', a))
                m_accel = a;
        } else if (cmd == "SET_VELOCITY_LIMIT") {
            if (const size_t p = r.raw.find("ACCEL="); p != std::string::npos)
                m_accel = std::strtod(r.raw.c_str() + p + 6, nullptr);
        } else if (cmd == "G4" || cmd == "M400") {
            r.stop = true;
        } else if (cmd == "G0" || cmd == "G1" || cmd == "G2" || cmd == "G3") {
            const double len   = move_length(reader, line, cmd == "G2" || cmd == "G3", cmd == "G3");
            const double de    = line.dist_E(reader);
            // E as written, in double: the reader's float loses the decimals of a long absolute E.
            if (const auto [pos, len] = find_e(r.raw); pos != std::string::npos) {
                r.has_e = true;
                r.e     = std::strtod(r.raw.c_str() + pos, nullptr);
            }
            r.de = de;
            r.speed = line.new_F(reader) / 60.;
            r.accel = m_accel;
            if (len > 0.) {
                r.len  = len;
                r.u[0] = line.dist_X(reader) / len;
                r.u[1] = line.dist_Y(reader) / len;
                r.u[2] = line.dist_Z(reader) / len;
            } else if (r.speed > 0.) {
                r.dur  = std::abs(de) / r.speed; // retraction: the toolhead stands still
                r.stop = true;
            }
        }
        r.tool = m_tool;
        r.base = m_base[m_tool];
        r.zone = m_zone;
        recs.push_back(std::move(r));
    });

    // Time and flow of each move from its acceleration, not only from its feed rate: short moves never reach their
    // speed, so their real flow is lower than the feed rate says. Junction speeds follow Klipper's planner (junction
    // deviation from the square corner velocity), then a forward and a backward pass limit them by the acceleration.
    {
        std::vector<size_t> mv;
        for (size_t i = 0; i < recs.size(); ++i)
            if (recs[i].len > 0. && recs[i].speed > 0.)
                mv.push_back(i);
        // j[k]: speed at the start of move mv[k]; j[mv.size()]: at the end of the last one.
        std::vector<double> j(mv.size() + 1, 0.);
        for (size_t k = 1; k < mv.size(); ++k) {
            const Rec &a = recs[mv[k - 1]], &b = recs[mv[k]];
            bool stopped = false;
            for (size_t i = mv[k - 1] + 1; i <= mv[k]; ++i)
                stopped |= recs[i].stop;
            if (stopped)
                continue;
            double v2 = std::min(a.speed, b.speed);
            v2 *= v2;
            if (a.accel > 0. && b.accel > 0.) {
                const double cos_theta = -(a.u[0] * b.u[0] + a.u[1] * b.u[1] + a.u[2] * b.u[2]);
                if (cos_theta > 0.999999)
                    v2 = 0.;
                else {
                    const double c   = std::max(cos_theta, -0.999999);
                    const double sh  = std::sqrt(0.5 * (1. - c));
                    const double rjd = sh / (1. - sh);
                    const double th  = sh / std::sqrt(0.5 * (1. + c));
                    const double jd2 = rjd * m_scv * m_scv * (M_SQRT2 - 1.); // R_jd * junction_deviation * accel
                    v2 = std::min({v2, jd2, 0.5 * a.len * th * a.accel, 0.5 * b.len * th * b.accel});
                }
            }
            j[k] = std::sqrt(std::max(v2, 0.));
        }
        for (size_t k = 1; k < mv.size(); ++k) {
            const Rec &a = recs[mv[k - 1]];
            if (a.accel > 0.)
                j[k] = std::min(j[k], std::sqrt(j[k - 1] * j[k - 1] + 2. * a.accel * a.len));
        }
        for (size_t k = mv.size(); k-- > 1;) {
            const Rec &b = recs[mv[k]];
            if (b.accel > 0.)
                j[k] = std::min(j[k], std::sqrt(j[k + 1] * j[k + 1] + 2. * b.accel * b.len));
        }
        for (size_t k = 0; k < mv.size(); ++k) {
            Rec         &r  = recs[mv[k]];
            const double v  = r.speed, a = r.accel, v0 = std::min(j[k], v), v1 = std::min(j[k + 1], v);
            if (a <= 0.) {
                r.dur = r.len / v;
                continue;
            }
            const double d_acc = (v * v - v0 * v0) / (2. * a), d_dec = (v * v - v1 * v1) / (2. * a);
            if (d_acc + d_dec <= r.len)
                r.dur = (v - v0) / a + (v - v1) / a + (r.len - d_acc - d_dec) / v;
            else {
                const double vp = std::sqrt(std::max((2. * a * r.len + v0 * v0 + v1 * v1) / 2., 0.));
                r.dur = (vp - v0) / a + (vp - v1) / a;
            }
        }
    }
    for (Rec &r : recs) {
        if (r.len > 0. && r.de > 0. && r.dur > 0.)
            r.flow = r.de * tool(r.tool).filament_area / r.dur;
        layer_time += r.dur;
    }

    const bool first_layer = m_layer++ == 0;

    // Temperature each extrusion wants, NaN where nothing is adapted. The first layer is left alone.
    const double     nan = std::numeric_limits<double>::quiet_NaN();
    std::vector<double> want(recs.size(), nan);
    for (size_t i = 0; i < recs.size() && !first_layer; ++i) {
        const Rec  &r = recs[i];
        const Tool &t = tool(r.tool);
        if (r.flow <= 0. || r.base <= 0 || (!t.enabled && !m_zones))
            continue;
        want[i] = r.base + r.zone;
        if (t.enabled) {
            const double q    = t.max_flow > 0. ? std::min(r.flow / t.max_flow, 1.) : 0.;
            const double fast = t.short_layer_time > 0. ? std::max(1. - layer_time / t.short_layer_time, 0.) : 0.;
            want[i] += t.boost * q - t.reduce * (1. - q) - t.drop * fast + bonding_boost(r.base, layer_time, t);
        }
    }

    const auto range = [](const Tool &t, int base) {
        return std::make_pair(t.range_low > 0 ? std::min(t.range_low, base) : base, t.range_high > 0 ? std::max(t.range_high, base) : base);
    };
    const bool scale = !first_layer && scales_flow();

    // Zone pass being printed: its offset, extrusion time and the part of it spent away from the zone's temperature.
    int    pass_zone = 0;
    double pass_time = 0., pass_cold = 0.;
    const auto end_pass = [&]() {
        if (pass_zone != 0 && pass_time > 0.) {
            ++m_passes;
            if (pass_cold > 0.5 * pass_time)
                ++m_cold_passes;
        }
        pass_zone = 0;
        pass_time = pass_cold = 0.;
    };

    std::string out;
    out.reserve(gcode.size() + gcode.size() / 50);
    for (size_t i = 0; i < recs.size(); ++i) {
        Rec &r = recs[i];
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
                const auto [lo, hi] = range(t, r.base);
                const int temp = std::clamp(int(std::lround(sum / span)), lo, hi);
                if (std::abs(temp - m_last[r.tool]) >= step) {
                    out += m_emit(temp, r.tool);
                    m_last[r.tool]   = temp;
                    m_target[r.tool] = temp;
                }
            }
        }
        if (r.set_temp >= 0) {
            m_last[r.set_tool]   = r.set_temp;
            m_target[r.set_tool] = r.set_temp;
            if (r.wait)
                m_temp[r.set_tool] = r.set_temp;
        }

        // Nozzle temperature over this line: every heater moves towards its target at the hotend's rate.
        const double t0 = m_temp[std::min<size_t>(size_t(r.tool), m_temp.size() - 1)];
        for (size_t k = 0; k < m_temp.size() && r.dur > 0.; ++k) {
            const Tool  &tk = tool(int(k));
            const double d  = double(m_target[k]) - m_temp[k];
            m_temp[k] += std::clamp(d, -tk.cool_rate * r.dur, tk.heat_rate * r.dur);
        }
        const double temperature = 0.5 * (t0 + m_temp[std::min<size_t>(size_t(r.tool), m_temp.size() - 1)]);

        if (r.flow > 0. && !first_layer) {
            if (r.zone != pass_zone)
                end_pass();
            if (r.zone != 0) {
                const Tool &t       = tool(r.tool);
                const auto [lo, hi] = range(t, r.base);
                pass_zone           = r.zone;
                pass_time += r.dur;
                if (std::abs(temperature - std::clamp(r.base + r.zone, lo, hi)) > zone_tolerance)
                    pass_cold += r.dur;
            }
        }

        if (scale && r.has_e) {
            const Tool &t = tool(r.tool);
            if (r.flow > 0. && t.flow_curve.size() >= 2) {
                const double f  = flow_at(t.flow_curve, temperature) / flow_at(t.flow_curve, t.reference > 0 ? t.reference : r.base);
                const double de = r.de * f;
                if (m_relative_e)
                    replace_e(r.raw, de);
                else
                    m_e_shift += de - r.de;
            }
            if (!m_relative_e && m_e_shift != 0.)
                replace_e(r.raw, r.e + m_e_shift);
        }
        if (r.reset_e)
            m_e_shift = 0.;
        out += r.raw;
        out += '\n';
    }
    end_pass();
    return out;
}

} // namespace Slic3r
