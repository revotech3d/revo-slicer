// [r]evo engine – keeps every extrusion at or below the filament's maximum volumetric speed.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// Modules before this one change feed rates and extrusion (ramps, strength, flow moves, non-planar layers), so the
// limit the slicer applied no longer holds. An extrusion over filament_max_volumetric_speed of the active tool gets
// the feed rate that meets it; the planned feed rate comes back on the next move.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "../module.hpp"

namespace revo {
namespace {

class FlowLimit final : public Module
{
public:
    FlowLimit(const Settings &s)
    {
        const size_t n = std::max<size_t>(1, s.count("filament_max_volumetric_speed"));
        for (size_t i = 0; i < n; ++i) {
            const double d = s.num("filament_diameter", i, s.num("filament_diameter", 0, 1.75));
            m_max.push_back(s.num("filament_max_volumetric_speed", i));
            m_area.push_back(M_PI * d * d / 4.);
        }
        m_pos.relative_e = s.num("use_relative_e_distances") != 0.;
    }
    const char *name() const override { return "flow-limit"; }
    bool        enabled() const override
    {
        return std::any_of(m_max.begin(), m_max.end(), [](double v) { return v > 0.; });
    }
    std::string summary() const override
    {
        return m_slowed ? std::to_string(m_slowed) + " extrusions slowed to the filament flow limit" : std::string();
    }

    std::string process_layer(std::string gcode) override
    {
        std::string out;
        out.reserve(gcode.size() + gcode.size() / 50);
        size_t start = 0;
        while (start < gcode.size()) {
            size_t nl = gcode.find('\n', start);
            if (nl == std::string::npos)
                nl = gcode.size();
            const std::string raw = gcode.substr(start, nl - start);
            start                 = nl + 1;
            const Line l          = Line::parse(raw);
            std::string line      = raw;

            if (l.cmd.size() >= 2 && l.cmd[0] == 'T' && std::isdigit(static_cast<unsigned char>(l.cmd[1])))
                m_tool = std::min<size_t>(std::strtoul(l.cmd.c_str() + 1, nullptr, 10), m_max.size() - 1);
            else if (l.cmd == "G1" || l.cmd == "G0") {
                const double feed = l.has('F') ? l.get('F') : m_pos.f;
                const double de   = m_pos.de(l);
                const double dist = std::sqrt(std::pow(m_pos.dx(l), 2) + std::pow(m_pos.dy(l), 2) +
                                              std::pow(m_pos.dz(l), 2));
                const double max  = m_max[m_tool];
                double       out_f = feed;
                if (max > 0. && de > 0. && dist > 1e-6 && feed > 0.) {
                    const double flow = de * m_area[m_tool] / (dist / (feed / 60.));
                    if (flow > max * 1.001) {
                        out_f = std::floor(feed * max / flow);
                        ++m_slowed;
                    }
                }
                if (out_f != feed || (m_lowered && !l.has('F')))
                    line = with_feed(raw, l, out_f);
                m_lowered = out_f != feed;
            }
            m_pos.apply(l);
            out += line;
            if (nl < gcode.size())
                out += '\n';
        }
        return out;
    }

private:
    // The line with F replaced or added, comment kept.
    static std::string with_feed(const std::string &raw, const Line &l, double f)
    {
        const size_t sc   = raw.find(';');
        std::string  code = raw.substr(0, sc);
        std::string  tail = sc == std::string::npos ? std::string() : " " + raw.substr(sc);
        while (!code.empty() && (code.back() == ' ' || code.back() == '\t'))
            code.pop_back();
        char buf[32];
        std::snprintf(buf, sizeof(buf), "F%.0f", f);
        if (l.has('F')) {
            size_t p = code.find('F');
            size_t q = code.find_first_of(" \t", p);
            code.replace(p, q == std::string::npos ? std::string::npos : q - p, buf);
        } else
            code += std::string(" ") + buf;
        return code + tail;
    }

    std::vector<double> m_max, m_area;
    size_t              m_tool    = 0;
    Position            m_pos;
    bool                m_lowered = false;
    int                 m_slowed  = 0;
};

} // namespace

std::unique_ptr<Module> make_flow_limit(const Settings &s) { return std::make_unique<FlowLimit>(s); }

} // namespace revo
