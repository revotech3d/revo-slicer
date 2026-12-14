// [r]evo engine – keeps the XY motors out of the speed bands at which they resonate.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// A band, measured with an accelerometer on the toolhead, shows on the outer walls as vertical fine artifacts. The
// bands are belt speeds of a single motor, so the toolhead speed at which a motor reaches them depends on the move's
// direction: Cartesian X at |vx|, Y at |vy|; CoreXY motor A at |vx + vy|, B at |vx - vy|. Outer wall extrusions step
// down to the highest speed outside every band, unless that is below half of the planned speed.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "../module.hpp"

namespace revo {
namespace {

std::vector<std::pair<double, double>> parse_bands(const std::string &text)
{
    std::vector<std::pair<double, double>> bands;
    size_t                                 p = 0;
    while (p < text.size()) {
        size_t q = text.find_first_of(",;\n", p);
        if (q == std::string::npos)
            q = text.size();
        const std::string band = text.substr(p, q - p);
        const char       *s    = band.c_str();
        char             *end  = nullptr;
        const double      lo   = std::strtod(s, &end);
        if (end != s) {
            while (*end == ' ' || *end == '\t')
                ++end;
            if (*end == '-') {
                const char  *s2   = end + 1;
                char        *end2 = nullptr;
                const double hi   = std::strtod(s2, &end2);
                if (end2 != s2 && lo >= 0. && hi > lo)
                    bands.emplace_back(lo, hi);
            }
        }
        p = q + 1;
    }
    std::sort(bands.begin(), bands.end());
    return bands;
}

class MotorResonance final : public Module
{
public:
    MotorResonance(const Settings &s)
    {
        std::string text = s.str("motor_resonance_speeds");
        if (text.size() >= 2 && text.front() == '"' && text.back() == '"')
            text = text.substr(1, text.size() - 2);
        if (s.num("motor_resonance_enable", 0, 1.) != 0.)
            m_bands = parse_bands(text);
        m_corexy = s.num("motor_resonance_corexy") != 0.;
        m_pos.relative_e = s.num("use_relative_e_distances") != 0.;
    }
    const char *name() const override { return "motor-resonance"; }
    bool        enabled() const override { return !m_bands.empty(); }
    std::string summary() const override
    {
        return m_changed ? std::to_string(m_changed) + " outer wall moves slowed out of resonance bands" : std::string();
    }

    std::string process_layer(std::string gcode) override
    {
        std::string out;
        out.reserve(gcode.size() + gcode.size() / 100);
        size_t start = 0;
        while (start <= gcode.size()) {
            size_t nl = gcode.find('\n', start);
            if (nl == std::string::npos)
                nl = gcode.size();
            const std::string raw = gcode.substr(start, nl - start);
            start                 = nl + 1;
            if (raw.rfind(";TYPE:", 0) == 0)
                m_outer = raw.compare(6, std::string::npos, "Outer wall") == 0;
            const Line l = Line::parse(raw);
            const bool move = l.cmd == "G0" || l.cmd == "G1" || l.cmd == "G2" || l.cmd == "G3";
            if (move && l.has('F')) {
                m_base = m_cur = l.get('F');
            } else if (move) {
                const double dx = m_pos.dx(l), dy = m_pos.dy(l), de = m_pos.de(l);
                double       want = m_base;
                if (m_outer && de > 0. && (dx != 0. || dy != 0.))
                    want = 60. * speed(m_base / 60., dx, dy);
                if (std::abs(want - m_cur) > 1.) {
                    char buf[48];
                    std::snprintf(buf, sizeof(buf), "G1 F%.0f\n", want);
                    out += buf;
                    if (want != m_base)
                        ++m_changed;
                    m_cur = want;
                }
            }
            m_pos.apply(l);
            out += raw;
            out += '\n';
            if (nl == gcode.size())
                break;
        }
        return out;
    }

private:
    std::vector<std::pair<double, double>> m_bands;
    bool                                   m_corexy = false, m_outer = false;
    double                                 m_base = 0., m_cur = 0.;
    size_t                                 m_changed = 0;
    Position                               m_pos;

    double speed(double v0, double dx, double dy) const
    {
        const double len = len2(dx, dy);
        if (v0 <= 0. || len <= 0.)
            return v0;
        const double ux = dx / len, uy = dy / len;
        const double k[2] = {m_corexy ? std::abs(ux + uy) : std::abs(ux), m_corexy ? std::abs(ux - uy) : std::abs(uy)};
        std::vector<std::pair<double, double>> forbidden;
        for (double km : k) {
            if (km < 1e-6)
                continue;
            for (const auto &[lo, hi] : m_bands)
                forbidden.emplace_back(lo / km, hi / km);
        }
        double v = v0;
        for (bool moved = true; moved;) {
            moved = false;
            for (const auto &[lo, hi] : forbidden)
                if (v > lo && v < hi) {
                    v     = lo;
                    moved = true;
                }
        }
        return v >= 0.5 * v0 ? v : v0;
    }
};

} // namespace

std::unique_ptr<Module> make_motor_resonance(const Settings &s) { return std::make_unique<MotorResonance>(s); }

} // namespace revo
