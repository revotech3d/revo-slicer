// [r]evo engine – adaptive nozzle temperature.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// Raises the nozzle temperature ahead of high-flow extrusions and lowers it on layers that print too quickly to cool,
// by inserting M104 lines into each layer. The temperature of each extrusion is
//     base + boost * q - reduce * (1 - q) - drop * max(1 - layer_time / short_layer_time, 0) + bonding_boost(...),
//     q = min(flow / max_flow, 1)
// where base is the last temperature the G-code set for the tool. Move times come from a small motion planner
// (acceleration from M204 / SET_VELOCITY_LIMIT, junction speeds from the square corner velocity). Before each
// extrusion the time-weighted mean of that temperature over the next `lead` seconds is requested. Zones
// (;ZONE_TEMP:<offset> markers) add their offset. Layer bonding keeps the layer below above the glass temperature.
// A flow curve scales E by the modelled nozzle temperature. The first layer is left alone.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <utility>

#include "../module.hpp"

namespace revo {
namespace {

constexpr double PI = 3.14159265358979323846;

struct Tool
{
    bool   enabled          = false;
    double boost            = 0., drop = 0., bond = 0., bond_tau = 20., glass = 0., ambient = 25., reduce = 0.;
    double lead             = 3., max_flow = 0., short_layer_time = 0., filament_area = 0.;
    int    range_low        = 0, range_high = 0;
    double heat_rate        = 2., cool_rate = 2.;
    int    reference        = 0;
    std::vector<std::pair<double, double>> flow_curve;
};

std::vector<std::pair<double, double>> parse_flow_curve(const std::string &text)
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

double flow_at(const std::vector<std::pair<double, double>> &curve, double temperature)
{
    if (curve.empty())
        return 1.;
    if (temperature <= curve.front().first)
        return curve.front().second;
    if (temperature >= curve.back().first)
        return curve.back().second;
    auto hi = std::upper_bound(curve.begin(), curve.end(), temperature, [](double t, const auto &e) { return t < e.first; });
    auto lo = std::prev(hi);
    return lo->second + (hi->second - lo->second) * (temperature - lo->first) / (hi->first - lo->first);
}

constexpr double bond_margin = 15.;
constexpr int    step        = 2;
constexpr double zone_tolerance = 5.;

double bonding_boost(double base, double layer_time, const Tool &t)
{
    if (t.bond <= 0. || t.glass <= 0. || t.bond_tau <= 0. || layer_time <= 0. || base <= t.ambient)
        return 0.;
    const double target = t.glass + bond_margin;
    if (target <= t.ambient)
        return 0.;
    const double need = t.ambient + (target - t.ambient) * std::exp(std::min(layer_time / t.bond_tau, 20.));
    return std::clamp(need - base, 0., t.bond);
}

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

void replace_e(std::string &raw, double value)
{
    const auto [pos, len] = find_e(raw);
    if (pos == std::string::npos)
        return;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.5f", value);
    raw.replace(pos, len, buf);
}

class AdaptiveTemperature final : public Module
{
public:
    AdaptiveTemperature(const Settings &s, bool zones) : m_zones(zones)
    {
        const size_t n = std::max<size_t>(1, s.count("filament_diameter"));
        for (size_t i = 0; i < n; ++i) {
            Tool t;
            t.enabled          = s.num("adaptive_nozzle_temperature", i) != 0.;
            t.boost            = s.num("adaptive_nozzle_temperature_boost", i);
            t.drop             = s.num("adaptive_nozzle_temperature_drop", i);
            t.reduce           = s.num("adaptive_nozzle_temperature_reduce", i);
            t.lead             = s.num("adaptive_nozzle_temperature_lead", i, 3.);
            t.max_flow         = s.num("filament_max_volumetric_speed", i);
            t.short_layer_time = s.num("slow_down_layer_time", i);
            t.bond             = s.num("adaptive_nozzle_temperature_bonding", i);
            t.bond_tau         = s.num("adaptive_nozzle_temperature_cooling_time", i, 20.);
            t.glass            = s.num("temperature_vitrification", i);
            t.ambient          = std::max(25., s.num("chamber_temperature", i));
            const double d     = s.num("filament_diameter", i, 1.75);
            t.filament_area    = PI * d * d / 4.;
            t.range_low        = int(s.num("nozzle_temperature_range_low", i));
            t.range_high       = int(s.num("nozzle_temperature_range_high", i));
            t.reference        = int(s.num("nozzle_temperature", i));
            const std::vector<std::string> curves = s.strings("adaptive_nozzle_temperature_flow");
            if (!curves.empty())
                t.flow_curve = parse_flow_curve(curves[std::min(i, curves.size() - 1)]);
            const double hr = s.num("hotend_heating_rate", 0, 2.), cr = s.num("hotend_cooling_rate", 0, 2.);
            t.heat_rate = hr > 0. ? hr : 2.;
            t.cool_rate = cr > 0. ? cr : 2.;
            m_tools.push_back(t);
        }
        m_pos.relative_e = s.num("use_relative_e_distances") != 0.;
        m_relative_e     = m_pos.relative_e;
        m_accel          = std::max(0., s.num("machine_max_acceleration_extruding", 0, 0.));
        m_multi          = m_tools.size() > 1;
        m_base.assign(m_tools.size(), 0);
        m_last.assign(m_tools.size(), 0);
        for (size_t i = 0; i < m_tools.size(); ++i)
            m_base[i] = m_last[i] = m_tools[i].reference;
        m_target = m_base;
        m_temp.assign(m_base.begin(), m_base.end());
    }

    const char *name() const override { return "adaptive-temperature"; }

    bool enabled() const override
    {
        return m_zones || scales_flow() ||
               std::any_of(m_tools.begin(), m_tools.end(),
                           [](const Tool &t) { return t.enabled && (t.boost > 0. || t.drop > 0. || t.reduce > 0. || t.bond > 0.); });
    }

    std::vector<std::pair<std::string, double>> values() const override
    {
        return {{"cold_zone_passes", double(m_cold_passes)}, {"zone_passes", double(m_passes)}};
    }
    std::string summary() const override
    {
        if (m_cold_passes == 0)
            return {};
        return std::to_string(m_cold_passes) + " of " + std::to_string(m_passes) + " zone passes printed away from the zone temperature";
    }

    std::string process_layer(std::string gcode) override;

private:
    std::vector<Tool> m_tools;
    bool              m_zones = false, m_multi = false, m_relative_e = false;
    int               m_zone = 0, m_tool = 0;
    std::vector<int>  m_base, m_last, m_target;
    std::vector<double> m_temp;
    size_t            m_layer = 0;
    double            m_accel = 0., m_scv = 5., m_e_shift = 0.;
    size_t            m_passes = 0, m_cold_passes = 0;
    Position          m_pos;

    const Tool &tool(int idx) const { return m_tools[std::min<size_t>(size_t(std::max(idx, 0)), m_tools.size() - 1)]; }
    bool scales_flow() const
    {
        return std::any_of(m_tools.begin(), m_tools.end(), [](const Tool &t) { return t.flow_curve.size() >= 2; });
    }
    std::string emit(int temperature, int tool) const
    {
        std::string s = "M104 S" + std::to_string(temperature);
        if (m_multi)
            s += " T" + std::to_string(tool);
        return s + " ; adaptive\n";
    }
};

std::string AdaptiveTemperature::process_layer(std::string gcode)
{
    struct Rec
    {
        std::string raw;
        double      dur = 0., flow = 0.;
        int         tool = 0, base = 0, set_temp = -1, set_tool = 0;
        bool        wait = false;
        int         zone = 0;
        bool        has_e = false;
        double      e = 0., de = 0.;
        bool        reset_e = false;
        double      len = 0., speed = 0., accel = 0.;
        double      u[3] = {0., 0., 0.};
        bool        stop = false;
    };
    std::vector<Rec> recs;
    double           layer_time = 0.;

    size_t start = 0;
    while (start < gcode.size()) {
        size_t nl = gcode.find('\n', start);
        if (nl == std::string::npos)
            nl = gcode.size();
        Rec r;
        r.raw = gcode.substr(start, nl - start);
        start = nl + 1;
        const Line line = Line::parse(r.raw);
        const std::string &cmd = line.cmd;
        static const std::string zone_tag = ";ZONE_TEMP:";
        if (r.raw.compare(0, zone_tag.size(), zone_tag) == 0)
            m_zone = std::atoi(r.raw.c_str() + zone_tag.size());
        else if (const int t = tool_change(r.raw); t >= 0)
            m_tool = std::clamp(t, 0, int(m_tools.size()) - 1);
        else if (cmd == "M104" || cmd == "M109") {
            if (line.has('S')) {
                const int idx = line.has('T') ? std::clamp(int(line.get('T')), 0, int(m_tools.size()) - 1) : m_tool;
                m_base[idx] = int(std::lround(line.get('S')));
                r.set_temp  = m_base[idx];
                r.set_tool  = idx;
                r.wait      = cmd == "M109";
            }
        } else if (cmd == "G92") {
            r.reset_e = line.has('E');
        } else if (cmd == "M204") {
            if (line.has('P') || line.has('S'))
                m_accel = line.has('P') ? line.get('P') : line.get('S');
        } else if (cmd == "SET_VELOCITY_LIMIT") {
            if (const size_t p = r.raw.find("ACCEL="); p != std::string::npos)
                m_accel = std::strtod(r.raw.c_str() + p + 6, nullptr);
        } else if (cmd == "G4" || cmd == "M400") {
            r.stop = true;
        } else if (cmd == "G0" || cmd == "G1" || cmd == "G2" || cmd == "G3") {
            const bool   arc = cmd == "G2" || cmd == "G3";
            const double dx = m_pos.dx(line), dy = m_pos.dy(line), dz = m_pos.dz(line);
            double       len = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (arc && (line.has('I') || line.has('J'))) {
                const double i = line.get('I'), j = line.get('J');
                const double cx = m_pos.x + i, cy = m_pos.y + j, rr = len2(i, j);
                const double a0 = std::atan2(m_pos.y - cy, m_pos.x - cx), a1 = std::atan2(m_pos.y + dy - cy, m_pos.x + dx - cx);
                double sweep = cmd == "G3" ? a1 - a0 : a0 - a1;
                while (sweep <= 0.)
                    sweep += 2. * PI;
                len = len2(rr * sweep, dz);
            }
            const double de = m_pos.de(line);
            if (const auto [pos, l] = find_e(r.raw); pos != std::string::npos) {
                r.has_e = true;
                r.e     = std::strtod(r.raw.c_str() + pos, nullptr);
            }
            r.de    = de;
            r.speed = (line.has('F') ? line.get('F') : m_pos.f) / 60.;
            r.accel = m_accel;
            if (len > 0.) {
                r.len  = len;
                r.u[0] = dx / len, r.u[1] = dy / len, r.u[2] = dz / len;
            } else if (r.speed > 0.) {
                r.dur  = std::abs(de) / r.speed;
                r.stop = true;
            }
        }
        m_pos.apply(line);
        r.tool = m_tool;
        r.base = m_base[m_tool];
        r.zone = m_zone;
        recs.push_back(std::move(r));
        if (nl == gcode.size())
            break;
    }

    {
        std::vector<size_t> mv;
        for (size_t i = 0; i < recs.size(); ++i)
            if (recs[i].len > 0. && recs[i].speed > 0.)
                mv.push_back(i);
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
                    const double jd2 = rjd * m_scv * m_scv * (std::sqrt(2.) - 1.);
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
            Rec         &r = recs[mv[k]];
            const double v = r.speed, a = r.accel, v0 = std::min(j[k], v), v1 = std::min(j[k + 1], v);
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
    const double nan = std::numeric_limits<double>::quiet_NaN();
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
            const Tool &t = tool(r.tool);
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
                    out += emit(temp, r.tool);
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
        const size_t ti = std::min<size_t>(size_t(r.tool), m_temp.size() - 1);
        const double t0 = m_temp[ti];
        for (size_t k = 0; k < m_temp.size() && r.dur > 0.; ++k) {
            const Tool  &tk = tool(int(k));
            const double d  = double(m_target[k]) - m_temp[k];
            m_temp[k] += std::clamp(d, -tk.cool_rate * r.dur, tk.heat_rate * r.dur);
        }
        const double temperature = 0.5 * (t0 + m_temp[ti]);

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

} // namespace

std::unique_ptr<Module> make_adaptive_temperature(const Settings &s, bool zones)
{
    return std::make_unique<AdaptiveTemperature>(s, zones);
}

} // namespace revo
