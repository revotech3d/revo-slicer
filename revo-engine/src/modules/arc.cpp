// [r]evo engine – turns runs of short straight extrusions that follow a circle into G2/G3 arcs.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// Runs last, so every other module works on plain G1 moves. A run is consecutive G1 moves in XY that extrude, with no
// Z, no comment and no speed change inside it. It becomes an arc when every vertex lies within `arc_tolerance` of the
// circle through its first, middle and last point, it turns one way only, and every segment extrudes at the same
// rate, so the arc carries the run's whole E without moving material along the wall.
#include <cmath>
#include <cstdio>
#include <vector>

#include "../module.hpp"

namespace revo {
namespace {

struct Pt
{
    double x, y;
};

struct Seg
{
    Pt     to;
    double e, len;
    std::string raw;
};

class Arc final : public Module
{
public:
    Arc(const Settings &s)
    {
        m_on             = s.num("arc_moves", 0, 0.) != 0.;
        m_tol            = s.num("arc_tolerance", 0, 0.01);
        m_min_r          = s.num("arc_min_radius", 0, 2.);
        m_pos.relative_e = s.num("use_relative_e_distances") != 0.;
    }
    const char *name() const override { return "arc"; }
    bool        enabled() const override { return m_on && m_pos.relative_e; }
    std::string summary() const override
    {
        return std::to_string(m_arcs) + " arcs replace " + std::to_string(m_lines) + " straight moves";
    }

    std::string process_layer(std::string gcode) override
    {
        std::string out;
        out.reserve(gcode.size());
        size_t start = 0;
        while (start <= gcode.size()) {
            size_t nl = gcode.find('\n', start);
            if (nl == std::string::npos)
                nl = gcode.size();
            const std::string raw = gcode.substr(start, nl - start);
            start                 = nl + 1;
            const Line l          = Line::parse(raw);
            const bool candidate  = l.cmd == "G1" && (l.has('X') || l.has('Y')) && !l.has('Z') && l.has('E') &&
                                   raw.find(';') == std::string::npos && (!l.has('F') || m_run.empty());
            if (candidate) {
                const double dx = m_pos.dx(l), dy = m_pos.dy(l), e = m_pos.de(l);
                const double len = std::hypot(dx, dy);
                if (e > 0. && len > 1e-4) {
                    if (m_run.empty()) {
                        m_start = {m_pos.x, m_pos.y};
                        m_f     = l.has('F') ? l.get('F') : 0.;
                    }
                    m_pos.apply(l);
                    m_run.push_back({{m_pos.x, m_pos.y}, e, len, raw});
                    continue;
                }
            }
            flush(out);
            m_pos.apply(l);
            out += raw;
            out += '\n';
        }
        flush(out);
        return out;
    }

private:
    // Circle through three points; false when they are (nearly) collinear.
    static bool circle(Pt a, Pt b, Pt c, Pt &o, double &r)
    {
        const double d = 2. * (a.x * (b.y - c.y) + b.x * (c.y - a.y) + c.x * (a.y - b.y));
        if (std::abs(d) < 1e-9)
            return false;
        const double a2 = a.x * a.x + a.y * a.y, b2 = b.x * b.x + b.y * b.y, c2 = c.x * c.x + c.y * c.y;
        o = {(a2 * (b.y - c.y) + b2 * (c.y - a.y) + c2 * (a.y - b.y)) / d,
             (a2 * (c.x - b.x) + b2 * (a.x - c.x) + c2 * (b.x - a.x)) / d};
        r = std::hypot(a.x - o.x, a.y - o.y);
        return true;
    }

    // Does run[i..j] (end points) fit one arc? Sets the centre and direction.
    bool fits(size_t i, size_t j, Pt &o, bool &ccw) const
    {
        const Pt a = i == 0 ? m_start : m_run[i - 1].to, c = m_run[j].to, b = m_run[(i + j) / 2].to;
        double   r = 0.;
        if (!circle(a, b, c, o, r) || r < m_min_r || r > 500.)
            return false;
        double rate = 0., length = 0.;
        for (size_t k = i; k <= j; ++k)
            rate += m_run[k].e, length += m_run[k].len;
        rate /= length;
        Pt     p     = a;
        int    sign  = 0;
        double sweep = 0.;
        for (size_t k = i; k <= j; ++k) {
            const Pt q = m_run[k].to;
            if (std::abs(std::hypot(q.x - o.x, q.y - o.y) - r) > m_tol)
                return false;
            // The chord's midpoint must stay near the circle too, or a long segment cuts a corner.
            const Pt mid{(p.x + q.x) / 2., (p.y + q.y) / 2.};
            if (r - std::hypot(mid.x - o.x, mid.y - o.y) > m_tol)
                return false;
            const double cr = (p.x - o.x) * (q.y - o.y) - (p.y - o.y) * (q.x - o.x);
            const int    s  = cr > 0. ? 1 : -1;
            if (sign && s != sign)
                return false;
            sign = s;
            sweep += std::abs(std::atan2(cr, (p.x - o.x) * (q.x - o.x) + (p.y - o.y) * (q.y - o.y)));
            if (std::abs(m_run[k].e / m_run[k].len - rate) > 0.05 * rate)
                return false;
            p = q;
        }
        ccw = sign > 0;
        return sweep < 1.9 * M_PI;
    }

    void flush(std::string &out)
    {
        size_t i = 0;
        while (i < m_run.size()) {
            // Grow the arc as far as it fits; it needs at least four segments to be worth it.
            size_t best = i;
            Pt     o{}, bo{};
            bool   ccw = false, bccw = false;
            for (size_t j = i + 3; j < m_run.size() && fits(i, j, o, ccw); ++j)
                best = j, bo = o, bccw = ccw;
            if (best == i) {
                out += m_run[i].raw;
                out += '\n';
                ++i;
                continue;
            }
            const Pt a = i == 0 ? m_start : m_run[i - 1].to;
            double   e = 0.;
            for (size_t k = i; k <= best; ++k)
                e += m_run[k].e;
            char buf[160];
            int  n = std::snprintf(buf, sizeof(buf), "%s X%.3f Y%.3f I%.3f J%.3f E%.5f", bccw ? "G3" : "G2",
                                   m_run[best].to.x, m_run[best].to.y, bo.x - a.x, bo.y - a.y, e);
            if (i == 0 && m_f > 0.)
                std::snprintf(buf + n, sizeof(buf) - n, " F%.0f", m_f);
            out += buf;
            out += '\n';
            ++m_arcs;
            m_lines += best - i + 1;
            i = best + 1;
        }
        m_run.clear();
    }

    bool             m_on = false;
    double           m_tol = 0.01, m_f = 0.;
    // Klipper cuts every arc into [gcode_arcs] resolution steps: tight curves stay as the slicer's own segments.
    double           m_min_r = 2.;
    Position         m_pos;
    Pt               m_start{};
    std::vector<Seg> m_run;
    size_t           m_arcs = 0, m_lines = 0;
};

} // namespace

std::unique_ptr<Module> make_arc(const Settings &s) { return std::make_unique<Arc>(s); }

} // namespace revo
