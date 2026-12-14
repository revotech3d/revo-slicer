// [r]evo engine – travel moves: no retraction and no lift where the nozzle stays over the part.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// A travel that starts and ends inside the layer's outer walls and does not leave them on the way oozes onto the part
// it prints next anyway, so its retraction, wipe and Z lift only cost time. Such a travel up to `comb_max_travel`
// keeps none of them. Any other travel shorter than `z_hop_min_travel` keeps its retraction and loses only the lift.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "../module.hpp"

namespace revo {
namespace {

struct P
{
    double x, y;
};
using Loop = std::vector<P>;

bool inside(const std::vector<Loop> &loops, const P &p)
{
    bool in = false; // even-odd over every outer wall loop: holes come out
    for (const Loop &l : loops) {
        // A loop whose box does not hold the point crosses the ray an even number of times: skip it. The box is
        // kept as the loop's last two entries (min, max).
        const P &lo = l[l.size() - 2], &hi = l.back();
        if (p.x < lo.x || p.x > hi.x || p.y < lo.y || p.y > hi.y)
            continue;
        const size_t n = l.size() - 2;
        for (size_t i = 0, j = n - 1; i < n; j = i++)
            if ((l[i].y > p.y) != (l[j].y > p.y) &&
                p.x < (l[j].x - l[i].x) * (p.y - l[i].y) / (l[j].y - l[i].y) + l[i].x)
                in = !in;
    }
    return in;
}

bool path_inside(const std::vector<Loop> &loops, const std::vector<P> &path)
{
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        const double len = len2(path[i + 1].x - path[i].x, path[i + 1].y - path[i].y);
        const int    n   = std::max(1, int(std::ceil(len / 0.5)));
        for (int k = 0; k <= n; ++k) {
            const double t = double(k) / n;
            if (!inside(loops, {path[i].x + t * (path[i + 1].x - path[i].x), path[i].y + t * (path[i + 1].y - path[i].y)}))
                return false;
        }
    }
    return true;
}


bool seg_cross(const P &a, const P &b, const P &c, const P &d)
{
    auto side = [](const P &p, const P &q, const P &r) { return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x); };
    const double d1 = side(a, b, c), d2 = side(a, b, d), d3 = side(c, d, a), d4 = side(c, d, b);
    return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0));
}

double path_len(const std::vector<P> &p)
{
    double l = 0.;
    for (size_t i = 0; i + 1 < p.size(); ++i)
        l += len2(p[i + 1].x - p[i].x, p[i + 1].y - p[i].y);
    return l;
}

// A route from a to b that stays inside the part, going round the holes the straight line crosses: along the hole's
// wall pushed `off` mm into the material, the shorter way round. Empty when there is none within `depth` holes.
std::vector<P> route(const std::vector<Loop> &loops, const P &a, const P &b, int depth, double off = 0.6)
{
    if (path_inside(loops, {a, b}))
        return {a, b};
    if (depth <= 0)
        return {};
    // The first hole the straight line crosses.
    const Loop *hole = nullptr;
    double      best = 1e300;
    for (const Loop &l : loops) {
        const size_t n = l.size() - 2;
        P c{0., 0.};
        for (size_t i = 0; i < n; ++i)
            c = {c.x + l[i].x / n, c.y + l[i].y / n};
        if (inside(loops, c))
            continue; // not a hole (or not a simple one)
        for (size_t i = 0, j = n - 1; i < n; j = i++)
            if (seg_cross(a, b, l[j], l[i])) {
                const double d = len2(c.x - a.x, c.y - a.y);
                if (d < best)
                    best = d, hole = &l;
                break;
            }
    }
    if (!hole)
        return {};
    const size_t n = hole->size() - 2;
    P c{0., 0.};
    for (size_t i = 0; i < n; ++i)
        c = {c.x + (*hole)[i].x / n, c.y + (*hole)[i].y / n};
    std::vector<P> ring(n);
    for (size_t i = 0; i < n; ++i) {
        const P &q = (*hole)[i];
        const double r = len2(q.x - c.x, q.y - c.y);
        ring[i] = r < 1e-9 ? q : P{q.x + (q.x - c.x) / r * off, q.y + (q.y - c.y) / r * off};
    }
    auto nearest = [&](const P &p) {
        size_t k = 0;
        double d = 1e300;
        for (size_t i = 0; i < n; ++i)
            if (const double e = len2(ring[i].x - p.x, ring[i].y - p.y); e < d)
                d = e, k = i;
        return k;
    };
    const size_t ia = nearest(a), ib = nearest(b);
    std::vector<P> bestp;
    for (int dir : {1, -1}) {
        std::vector<P> around;
        for (size_t k = ia;; k = (k + n + dir) % n) {
            around.push_back(ring[k]);
            if (k == ib || around.size() > n)
                break;
        }
        if (!path_inside(loops, around))
            continue;
        std::vector<P> head = route(loops, a, around.front(), depth - 1), tail = route(loops, around.back(), b, depth - 1);
        if (head.empty() || tail.empty())
            continue;
        std::vector<P> full = head;
        full.insert(full.end(), around.begin() + 1, around.end() - (around.size() > 1 ? 1 : 0));
        full.insert(full.end(), tail.begin(), tail.end());
        if (bestp.empty() || path_len(full) < path_len(bestp))
            bestp = full;
    }
    return bestp;
}

std::vector<std::string> split(const std::string &s)
{
    std::vector<std::string> v;
    size_t                   a = 0;
    for (;;) {
        size_t b = s.find('\n', a);
        v.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos)
            return v;
        a = b + 1;
    }
}

std::string feed_only(const Line &l)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "G1 F%g", l.get('F'));
    return buf;
}

// The line without its Z word.
std::string drop_z(const std::string &raw)
{
    std::string out;
    size_t      i = 0;
    const size_t end = std::min(raw.find(';'), raw.size());
    while (i < end) {
        if ((raw[i] == 'Z' || raw[i] == 'z') && i > 0 && raw[i - 1] == ' ') {
            size_t j = i + 1;
            while (j < end && raw[j] != ' ')
                ++j;
            while (j < end && raw[j] == ' ')
                ++j;
            i = j;
            continue;
        }
        out += raw[i++];
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out + raw.substr(end);
}

bool is_move(const Line &l) { return l.cmd == "G0" || l.cmd == "G1"; }

class Travel final : public Module
{
public:
    Travel(const Settings &s)
    {
        m_comb   = s.num("comb_max_travel");
        m_hop    = s.num("z_hop_min_travel");
        m_route  = s.num("continuous_paths", 0, 0.) != 0.;
        m_speed  = 60. * s.num("travel_speed", 0, 200.);
        m_pos.relative_e = s.num("use_relative_e_distances") != 0.;
        m_on     = m_pos.relative_e && s.num("use_firmware_retraction") == 0. && (m_comb > 0. || m_hop > 0.) && s.num("path_optimization", 0, 1.) != 0. &&
               s.num("belt_printer") == 0.;
    }
    const char *name() const override { return "travel"; }
    bool        enabled() const override { return m_on; }
    std::string summary() const override
    {
        if (!m_retract && !m_lift)
            return {};
        return std::to_string(m_retract) + " retractions and " + std::to_string(m_lift) + " lifts removed, " +
               std::to_string(m_routed) + " travels routed round holes";
    }

    std::vector<std::pair<std::string, double>> values() const override
    {
        return {{"retractions_removed", double(m_retract)}, {"lifts_removed", double(m_lift)}, {"travels_routed", double(m_routed)}};
    }

    std::string process_layer(std::string gcode) override
    {
        const std::vector<std::string> raw = split(gcode);
        std::vector<Line>              lines;
        lines.reserve(raw.size());
        for (const std::string &r : raw)
            lines.push_back(Line::parse(r));

        // Positions before every line, and the outer wall loops of this layer.
        std::vector<Position> before(lines.size());
        std::vector<Loop>     loops;
        {
            Position pos = m_pos;
            bool     outer = false;
            Loop     cur;
            auto     close = [&]() {
                if (cur.size() >= 3 && len2(cur.front().x - cur.back().x, cur.front().y - cur.back().y) < 2.) {
                    P lo = cur.front(), hi = cur.front();
                    for (const P &q : cur) {
                        lo = {std::min(lo.x, q.x), std::min(lo.y, q.y)};
                        hi = {std::max(hi.x, q.x), std::max(hi.y, q.y)};
                    }
                    cur.push_back(lo);
                    cur.push_back(hi);
                    loops.push_back(cur);
                }
                cur.clear();
            };
            for (size_t i = 0; i < lines.size(); ++i) {
                before[i]     = pos;
                const Line &l = lines[i];
                if (raw[i].rfind(";TYPE:", 0) == 0) {
                    close();
                    outer = raw[i].compare(6, std::string::npos, "Outer wall") == 0;
                } else if (is_move(l) && (l.has('X') || l.has('Y'))) {
                    if (outer && pos.de(l) > 0.) {
                        if (cur.empty())
                            cur.push_back({pos.x, pos.y});
                    } else
                        close();
                }
                pos.apply(l);
                if (is_move(l) && outer && pos.de(l) >= 0. && !cur.empty() && (l.has('X') || l.has('Y')))
                    cur.push_back({pos.x, pos.y});
            }
            close();
            m_pos = pos;
        }

        std::vector<std::string> out;
        out.reserve(raw.size());
        for (size_t i = 0; i < lines.size();) {
            const Line &l = lines[i];
            if (!(is_move(l) && !l.has('X') && !l.has('Y') && !l.has('Z') && before[i].de(l) < 0.)) {
                out.push_back(raw[i++]);
                continue;
            }
            // A retraction: find its deretraction, with only travels, wipes, lifts and harmless commands between.
            size_t j = i + 1;
            bool   ok = true;
            double e  = before[i].de(l);
            for (; j < lines.size(); ++j) {
                const Line &m = lines[j];
                const std::string &r = raw[j];
                if (is_move(m)) {
                    const double de = before[j].de(m);
                    if (de > 0. && !m.has('X') && !m.has('Y') && !m.has('Z'))
                        break; // deretraction
                    if (de > 0.) {
                        ok = false;
                        break;
                    }
                    e += de;
                } else if (r.rfind(";LAYER_CHANGE", 0) == 0 || r.rfind(";TYPE:", 0) == 0 || m.cmd == "G2" || m.cmd == "G3" ||
                           m.cmd == "G92" || m.cmd == "T0" || (!m.cmd.empty() && m.cmd[0] == 'T') || m.cmd == "M600") {
                    ok = false;
                    break;
                }
            }
            if (!ok || j >= lines.size()) {
                out.push_back(raw[i++]);
                continue;
            }
            const double back = before[j].de(lines[j]);
            // Travel path from the end of the wipe, the lift and what the wipe drags along.
            std::vector<P> path{{before[i].x, before[i].y}};
            double         len   = 0.;
            bool           lifted = false, wipe = false, same_object = true;
            std::string    object;
            for (size_t k = i; k <= j; ++k) {
                const Line &m = lines[k];
                if (raw[k].rfind(";WIPE_START", 0) == 0)
                    wipe = true;
                if (raw[k].rfind(";WIPE_END", 0) == 0)
                    wipe = false;
                if (m.cmd == "EXCLUDE_OBJECT_START" || m.cmd == "EXCLUDE_OBJECT_END") {
                    const size_t n = raw[k].find("NAME=");
                    const std::string name = n == std::string::npos ? std::string() : raw[k].substr(n + 5);
                    if (object.empty())
                        object = name;
                    else if (name != object)
                        same_object = false;
                }
                if (!is_move(m))
                    continue;
                if (m.has('Z') && before[k].dz(m) > 0.)
                    lifted = true;
                if ((m.has('X') || m.has('Y')) && !wipe && before[k].de(m) == 0.) {
                    const P q{before[k].x + before[k].dx(m), before[k].y + before[k].dy(m)};
                    len += len2(q.x - path.back().x, q.y - path.back().y);
                    path.push_back(q);
                }
            }
            bool comb = m_comb > 0. && same_object && std::abs(e + back) < 1e-4 && len <= m_comb &&
                        before[j].z == before[i].z && path_inside(loops, path);
            // [r]evo: with continuous paths, a travel the slicer sends across a hole goes round it instead, inside
            // the part, when the way round adds at most 3 mm, which the saved retraction pays for, and stays within the comb length.
            std::vector<P> detour;
            if (!comb && m_route && m_comb > 0. && same_object && std::abs(e + back) < 1e-4 && before[j].z == before[i].z &&
                path.size() >= 2) {
                const P a = path.front(), b = path.back();
                const double straight = len2(b.x - a.x, b.y - a.y);
                // Ends sit on walls: route from 0.3 mm off them, then join the ends.
                if (straight > 0.7) {
                    const P ua{a.x + (b.x - a.x) / straight * 0.3, a.y + (b.y - a.y) / straight * 0.3};
                    const P ub{b.x - (b.x - a.x) / straight * 0.3, b.y - (b.y - a.y) / straight * 0.3};
                    std::vector<P> r = route(loops, ua, ub, 3);
                    if (!r.empty()) {
                        r.front() = a;
                        r.back()  = b;
                        const double rl = path_len(r);
                        if (rl <= m_comb && rl <= straight + 3.) {
                            detour = r;
                            comb   = true;
                        }
                    }
                }
            }
            const bool unlift = lifted && !comb && m_hop > 0. && len < m_hop && before[j].z == before[i].z;
            if (!comb && !unlift) {
                out.push_back(raw[i++]);
                continue;
            }
            wipe = false;
            for (size_t k = i; k <= j; ++k) {
                const Line &m = lines[k];
                if (raw[k].rfind(";WIPE_START", 0) == 0) {
                    wipe = true;
                    if (comb)
                        continue;
                }
                if (raw[k].rfind(";WIPE_END", 0) == 0) {
                    wipe = false;
                    if (comb)
                        continue;
                }
                if (!is_move(m)) {
                    out.push_back(raw[k]);
                    continue;
                }
                const bool xy = m.has('X') || m.has('Y');
                if (comb && (k == i || k == j || (wipe && before[k].de(m) != 0.) || (wipe && !xy) || (!xy && m.has('E')))) {
                    if (m.has('F'))
                        out.push_back(feed_only(m));
                    continue;
                }
                if (m.has('Z') && !xy) {
                    if (m.has('F'))
                        out.push_back(feed_only(m));
                    continue;
                }
                if (!detour.empty())
                    continue; // the travel moves are replaced by the detour below
                out.push_back(m.has('Z') ? drop_z(raw[k]) : raw[k]);
            }
            if (!detour.empty()) {
                // Before the deretraction's place (now dropped): the route, at travel speed.
                for (size_t q = 1; q < detour.size(); ++q) {
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f F%.0f", detour[q].x, detour[q].y, m_speed);
                    out.push_back(buf);
                }
                ++m_routed;
            }
            comb ? ++m_retract : ++m_lift;
            i = j + 1;
        }
        std::string s;
        s.reserve(gcode.size());
        for (size_t k = 0; k < out.size(); ++k) {
            s += out[k];
            if (k + 1 < out.size())
                s += '\n';
        }
        return s;
    }

private:
    double   m_comb = 0., m_hop = 0., m_speed = 12000.;
    bool     m_route = false;
    size_t   m_routed = 0;
    bool     m_on = false;
    size_t   m_retract = 0, m_lift = 0;
    Position m_pos;
};

} // namespace

std::unique_ptr<Module> make_travel(const Settings &s) { return std::make_unique<Travel>(s); }

} // namespace revo
