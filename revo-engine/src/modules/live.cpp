// [r]evo engine – markers for live control in Revo OS, and no move longer than the machine should be stuck in.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// The slicer names the feature type and the layer only in comments, which the firmware never reads. Revo OS keeps
// settings made in the panel per feature type until the end of the print, so it needs them as commands:
// "_REVO_LAYER N=<n>" after each ;LAYER_CHANGE and "_REVO_TYPE T=<type>" after each ;TYPE:. Runs last.
// Straight moves longer than `live_max_move` are cut into equal pieces: a pause or a setting from the panel then
// waits for one piece, not for a whole long line.
#include <cctype>
#include <cmath>
#include <cstdio>

#include "../module.hpp"

namespace revo {
namespace {

class Live final : public Module
{
public:
    Live(const Settings &s)
    {
        m_on             = s.num("revo_live_control", 0, 0.) != 0.;
        m_max            = s.num("live_max_move", 0, 30.);
        m_pos.relative_e = s.num("use_relative_e_distances") != 0.;
    }
    const char *name() const override { return "live"; }
    bool        enabled() const override { return m_on; }
    std::string summary() const override
    {
        return std::to_string(m_layer) + " layers and " + std::to_string(m_types) + " feature changes marked, " +
               std::to_string(m_split) + " long moves split";
    }

    std::string process_layer(std::string gcode) override
    {
        std::string out;
        out.reserve(gcode.size() + gcode.size() / 50);
        size_t start = 0;
        while (start <= gcode.size()) {
            size_t nl = gcode.find('\n', start);
            if (nl == std::string::npos)
                nl = gcode.size();
            const std::string raw = gcode.substr(start, nl - start);
            start                 = nl + 1;
            const Line l          = Line::parse(raw);
            if (l.cmd == "G1" && (l.has('X') || l.has('Y')) && !l.has('Z') && raw.find(';') == std::string::npos &&
                m_max > 0.) {
                const double dx = m_pos.dx(l), dy = m_pos.dy(l), len = std::hypot(dx, dy);
                if (len > m_max) {
                    const int    n  = int(std::ceil(len / m_max));
                    const double e  = l.has('E') ? m_pos.de(l) : 0.;
                    const double x0 = m_pos.x, y0 = m_pos.y;
                    for (int i = 1; i <= n; ++i) {
                        char buf[96];
                        int  k = std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f", x0 + dx * i / n, y0 + dy * i / n);
                        if (l.has('E'))
                            k += std::snprintf(buf + k, sizeof(buf) - k, " E%.5f", e / n);
                        if (i == 1 && l.has('F'))
                            std::snprintf(buf + k, sizeof(buf) - k, " F%.0f", l.get('F'));
                        out += buf;
                        out += '\n';
                    }
                    m_pos.apply(l);
                    ++m_split;
                    continue;
                }
            }
            m_pos.apply(l);
            out += raw;
            out += '\n';
            if (raw.rfind(";LAYER_CHANGE", 0) == 0) {
                out += "_REVO_LAYER N=" + std::to_string(++m_layer) + "\n";
            } else if (raw.rfind(";TYPE:", 0) == 0) {
                std::string t;
                for (char c : raw.substr(6))
                    t += c == ' ' ? '_' : char(std::tolower((unsigned char) c));
                out += "_REVO_TYPE T=" + t + "\n";
                ++m_types;
            }
        }
        if (!out.empty() && out.back() == '\n')
            out.pop_back();
        return out;
    }

private:
    bool     m_on = false;
    double   m_max = 30.;
    Position m_pos;
    size_t   m_layer = 0, m_types = 0, m_split = 0;
};

} // namespace

std::unique_ptr<Module> make_live(const Settings &s) { return std::make_unique<Live>(s); }

} // namespace revo
