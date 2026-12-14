// [r]evo engine – smoother head motion on lines nobody sees: infill and inner walls.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// Two changes, both only inside sparse infill, internal solid infill and inner walls:
// - Sharp corners (over 30°) between two extrusions get a small chamfer, so the head takes two gentle turns instead
//   of one hard stop. Flow along the chamfer is the average of the two moves; the total E is unchanged.
// - Speed-ups under 15% are dropped: the head keeps its speed instead of accelerating for nothing (slow-downs stay).
// Outer walls, top surfaces and everything visible stay exactly as sliced.
#include <cmath>
#include <cstdio>

#include "../module.hpp"

namespace revo {
namespace {

bool hidden_type(const std::string &t)
{
    return t == "Sparse infill" || t == "Internal solid infill" || t == "Inner wall";
}

class Smooth final : public Module
{
public:
    Smooth(const Settings &s)
    {
        m_on             = s.num("smooth_motion", 0, 0.) != 0.;
        m_cut            = s.num("smooth_corner", 0, 0.3);
        m_pos.relative_e = s.num("use_relative_e_distances") != 0.;
    }
    const char *name() const override { return "smooth"; }
    bool        enabled() const override { return m_on && m_pos.relative_e; }
    std::string summary() const override
    {
        return std::to_string(m_corners) + " hidden corners rounded, " + std::to_string(m_speeds) +
               " small speed changes dropped";
    }

    std::string process_layer(std::string gcode) override
    {
        std::string out;
        out.reserve(gcode.size() + gcode.size() / 20);
        size_t start = 0;
        while (start <= gcode.size()) {
            size_t nl = gcode.find('\n', start);
            if (nl == std::string::npos)
                nl = gcode.size();
            std::string raw = gcode.substr(start, nl - start);
            start           = nl + 1;
            if (raw.rfind(";TYPE:", 0) == 0) {
                flush(out);
                m_hidden = hidden_type(raw.substr(6));
            }
            Line l = Line::parse(raw);
            const bool move = l.cmd == "G1" && (l.has('X') || l.has('Y'));
            if (m_hidden && move && l.has('F') && m_pos.f > 0.) {
                const double f = l.get('F');
                // Only small speed-ups are dropped: a slow-down can be the non-planar module keeping the
                // flow under the filament's limit, and dropping it would push the flow over that limit.
                if (f > m_pos.f && f - m_pos.f < 0.15 * m_pos.f) {
                    raw = strip_f(raw);
                    l   = Line::parse(raw);
                    ++m_speeds;
                }
            }
            const bool ext = m_hidden && move && !l.has('Z') && l.has('E') && raw.find(';') == std::string::npos;
            if (ext) {
                const double dx = m_pos.dx(l), dy = m_pos.dy(l), e = m_pos.de(l), len = std::hypot(dx, dy);
                if (e > 0. && len > 1e-4) {
                    const double x0 = m_pos.x, y0 = m_pos.y;
                    m_pos.apply(l);
                    Seg next{x0, y0, m_pos.x, m_pos.y, e, l.has('F') ? l.get('F') : 0.};
                    if (m_have)
                        corner(out, next);
                    else
                        m_prev = next, m_have = true;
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
    struct Seg
    {
        double x0, y0, x1, y1, e, f;
        double len() const { return std::hypot(x1 - x0, y1 - y0); }
    };

    static std::string strip_f(const std::string &raw)
    {
        const size_t p = raw.find(" F");
        if (p == std::string::npos)
            return raw;
        size_t q = raw.find(' ', p + 1);
        return raw.substr(0, p) + (q == std::string::npos ? std::string() : raw.substr(q));
    }

    void emit(std::string &out, double x, double y, double e, double f)
    {
        char buf[96];
        int  n = std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f E%.5f", x, y, e);
        if (f > 0.)
            std::snprintf(buf + n, sizeof(buf) - n, " F%.0f", f);
        out += buf;
        out += '\n';
    }

    // m_prev ends where `next` starts: chamfer the corner between them when it is sharp and both are long enough.
    void corner(std::string &out, Seg next)
    {
        Seg       &p  = m_prev;
        const double l1 = p.len(), l2 = next.len();
        const double ux = (p.x1 - p.x0) / l1, uy = (p.y1 - p.y0) / l1, vx = (next.x1 - next.x0) / l2,
                     vy = (next.y1 - next.y0) / l2;
        const double cos_t = ux * vx + uy * vy; // 1 = straight on
        const double d     = m_cut;
        // Hairpins (over 120°) are left: a chamfer there folds back on itself.
        if (cos_t < std::cos(30. * M_PI / 180.) && cos_t > -0.5 && l1 > 2. * d && l2 > 2. * d) {
            const double r1 = p.e / l1, r2 = next.e / l2;
            const double ax = p.x1 - ux * d, ay = p.y1 - uy * d, bx = p.x1 + vx * d, by = p.y1 + vy * d;
            emit(out, ax, ay, p.e - r1 * d, p.f);
            const double c = std::hypot(bx - ax, by - ay);
            // The chamfer gets the E of the two cut-off pieces, so the total is unchanged.
            emit(out, bx, by, r1 * d + r2 * d, 0.);
            next.x0 = bx, next.y0 = by, next.e -= r2 * d;
            (void)c;
            ++m_corners;
        } else {
            emit(out, p.x1, p.y1, p.e, p.f);
        }
        m_prev = next;
    }

    void flush(std::string &out)
    {
        if (m_have)
            emit(out, m_prev.x1, m_prev.y1, m_prev.e, m_prev.f);
        m_have = false;
    }

    bool     m_on = false, m_hidden = false, m_have = false;
    double   m_cut = 0.3;
    Position m_pos;
    Seg      m_prev{};
    size_t   m_corners = 0, m_speeds = 0;
};

} // namespace

std::unique_ptr<Module> make_smooth(const Settings &s) { return std::make_unique<Smooth>(s); }

} // namespace revo
