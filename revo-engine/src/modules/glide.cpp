// [r]evo engine – travels that land on a path like a plane on a runway, and a Z-hop that fits the situation.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// A straight travel ends at the start of the next path at whatever angle the two make, so the head has to brake
// almost to a stop and turn on the spot. Here the travel leaves a path along its last direction ("take-off") and
// reaches the next one along its first direction ("landing"), on short curves, so the corners move to where the head
// is already slowing gently. Runs before flow_move, which then spreads the retraction and the lift along the curves.
//
// The Z-hop is raised where a hit is likely: a hot layer (short layer time, soft plastic; longer for materials that
// curl), a small island of the layer at either end of the travel (a pin, a tower), or a travel over an overhang or a
// bridge edge of the previous layer. Elsewhere it stays as sliced. The Z-hop works without the curves (smart_zhop).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "../gcode.hpp"
#include "../module.hpp"

namespace revo {
namespace {

struct Pt
{
    double x, y;
};


class Glide final : public Module
{
public:
    Glide(const Settings &s)
    {
        m_curves   = s.num("glide_travel", 0, 0.) != 0.;
        m_smart    = s.num("smart_zhop", 0, 0.) != 0. || m_curves;
        m_r_air    = s.num("glide_radius", 0, 2.);
        m_hot      = s.num("glide_hot_layer", 0, 10.);
        m_small    = s.num("glide_small_object", 0, 15.);
        m_hop_gain = s.num("smart_zhop_gain", 0, s.num("glide_hop_gain", 0, 1.5));
        // Materials that curl more lift sooner: PETG, ASA, ABS, PC, PA, TPU keep the layer "hot" for longer.
        std::string ft = s.strings("filament_type").empty() ? "" : s.strings("filament_type").front();
        for (char &c : ft)
            c = char(std::toupper((unsigned char) c));
        for (const char *m : {"PETG", "ASA", "ABS", "PC", "PA", "TPU", "PCTG"})
            if (ft.rfind(m, 0) == 0)
                m_curly = true;
        if (m_curly)
            m_hot *= 1.5;
        m_pos.relative_e = s.num("use_relative_e_distances") != 0.;
    }
    const char *name() const override { return "glide"; }
    bool        enabled() const override { return m_curves || m_smart; }
    std::string summary() const override
    {
        return std::to_string(m_land) + " landings and " + std::to_string(m_takeoff) + " take-offs on curves, " +
               std::to_string(m_hops) + " Z-hops raised (" + std::to_string(m_why[0]) + " hot layer, " +
               std::to_string(m_why[1]) + " small island, " + std::to_string(m_why[2]) + " over a curling edge)";
    }

    std::string process_layer(std::string gcode) override
    {
        // Read the layer once: every line with the position before it.
        std::vector<Line>        lines;
        std::vector<Position>    before;
        for (size_t a = 0; a <= gcode.size();) {
            size_t b = gcode.find('\n', a);
            if (b == std::string::npos)
                b = gcode.size();
            Line l = Line::parse(gcode.substr(a, b - a));
            a      = b + 1;
            before.push_back(m_pos);
            m_pos.apply(l);
            lines.push_back(std::move(l));
        }
        const bool hot = estimate_seconds(gcode) < m_hot;
        // This layer's extrusions on a 1 mm grid, for the size of the island at each end of a travel; edges that
        // may curl (overhangs, bridges) are kept for the next layer.
        m_cells.clear();
        std::set<long long> curl_now;
        std::string type;
        for (size_t i = 0; i < lines.size(); ++i) {
            if (lines[i].raw.rfind(";TYPE:", 0) == 0)
                type = lines[i].raw.substr(6);
            if (!is_extrusion(lines[i], before[i]))
                continue;
            Position p = before[i];
            p.apply(lines[i]);
            const bool curl = type.find("Overhang") != std::string::npos || type.find("Bridge") != std::string::npos;
            const double len = std::hypot(p.x - before[i].x, p.y - before[i].y);
            for (int k = 0, n = std::max(1, int(len / 0.5)); k <= n; ++k) {
                const double t = double(k) / n;
                const long long c = cell(before[i].x + (p.x - before[i].x) * t, before[i].y + (p.y - before[i].y) * t);
                m_cells.insert(c);
                if (curl)
                    curl_now.insert(c);
            }
        }

        std::vector<std::string> out(lines.size());
        for (size_t i = 0; i < lines.size(); ++i)
            out[i] = lines[i].raw;

        // Each travel: the lines between the last extrusion and the next one, with at least one XY move.
        size_t last_ext = SIZE_MAX;
        for (size_t i = 0; i < lines.size(); ++i) {
            if (!is_extrusion(lines[i], before[i]))
                continue;
            if (last_ext != SIZE_MAX && i > last_ext + 1)
                travel(lines, before, hot, last_ext, i, out);
            last_ext = i;
        }
        std::string res;
        res.reserve(gcode.size() + gcode.size() / 20);
        for (size_t i = 0; i < out.size(); ++i) {
            if (out[i] == "\x01")
                continue;
            if (!res.empty())
                res += '\n';
            res += out[i];
        }
        m_curl_prev = std::move(curl_now);
        return res;
    }

private:
    static long long cell(double x, double y) { return (long long) std::floor(x) * 100000 + (long long) std::floor(y); }

    // Size of the island of extrusions around (x, y): a flood over the grid, stopped once it is clearly large.
    double island(double x, double y) const
    {
        const long long c0 = cell(x, y);
        std::vector<long long> todo{c0};
        std::set<long long>    seen{c0};
        long long x0 = c0 / 100000, x1 = x0, y0 = c0 % 100000, y1 = y0;
        while (!todo.empty() && seen.size() < 4000) {
            const long long c = todo.back();
            todo.pop_back();
            const long long cx = c / 100000, cy = c % 100000;
            x0 = std::min(x0, cx), x1 = std::max(x1, cx), y0 = std::min(y0, cy), y1 = std::max(y1, cy);
            if (std::hypot(double(x1 - x0), double(y1 - y0)) >= m_small)
                return m_small;
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy) {
                    const long long n = (cx + dx) * 100000 + cy + dy;
                    if (m_cells.count(n) && seen.insert(n).second)
                        todo.push_back(n);
                }
        }
        return std::hypot(double(x1 - x0 + 1), double(y1 - y0 + 1));
    }

    static bool is_extrusion(const Line &l, const Position &p)
    {
        return (l.cmd == "G1" || l.cmd == "G0") && (l.has('X') || l.has('Y')) && l.has('E') && p.de(l) > 0.;
    }
    static bool is_xy_travel(const Line &l)
    {
        return (l.cmd == "G1" || l.cmd == "G0") && (l.has('X') || l.has('Y')) && !l.has('E');
    }

    // The line with its Z replaced.
    static std::string with_z(const std::string &raw, double z)
    {
        char buf[24];
        std::snprintf(buf, sizeof(buf), "Z%.3f", z);
        const size_t p = raw.find(" Z");
        if (p == std::string::npos)
            return raw;
        const size_t q = raw.find(' ', p + 1);
        return raw.substr(0, p + 1) + buf + (q == std::string::npos ? "" : raw.substr(q));
    }

    static Pt dir(const Position &p, const Line &l)
    {
        const double dx = p.dx(l), dy = p.dy(l), n = std::hypot(dx, dy);
        return n > 1e-6 ? Pt{dx / n, dy / n} : Pt{0., 0.};
    }

    // Quadratic Bézier from a through control c to b, without its first point.
    static void curve(std::vector<Pt> &pts, Pt a, Pt c, Pt b, int n = 3)
    {
        for (int k = 1; k <= n; ++k) {
            const double t = double(k) / n, u = 1. - t;
            pts.push_back({u * u * a.x + 2. * u * t * c.x + t * t * b.x, u * u * a.y + 2. * u * t * c.y + t * t * b.y});
        }
    }

    void travel(const std::vector<Line> &lines, const std::vector<Position> &before, bool hot, size_t a, size_t b, std::vector<std::string> &out)
    {
        // Only plain travels: XY legs, Z-only lift and drop, E-only retraction, feed changes and comments. Anything
        // else (a temperature, a macro, a tool change) keeps the travel as sliced.
        std::vector<size_t> legs;
        size_t lift = SIZE_MAX;
        for (size_t i = a + 1; i < b; ++i) {
            const Line &l = lines[i];
            if (is_xy_travel(l)) {
                legs.push_back(i);
                if (l.has('Z') && l.get('Z') > before[a].z + 1e-3 && lift == SIZE_MAX)
                    lift = i;
            }
            else if ((l.cmd == "G1" || l.cmd == "G0") && l.has('Z') && !l.has('X') && !l.has('Y')) {
                if (before[i].dz(l) > 0. && lift == SIZE_MAX)
                    lift = i;
            } else if (l.cmd == "G1" && l.has('E') && !l.has('X') && !l.has('Y')) {
            } else if (l.cmd == "G1" && l.params.size() == 1 && l.has('F')) {
            } else if (l.cmd.empty()) {
            } else if (l.raw.rfind("EXCLUDE_OBJECT", 0) == 0 || l.cmd == "SET_VELOCITY_LIMIT" || l.cmd == "M204") {
            } else
                return;
        }
        if (legs.empty())
            return;

        // Z-hop fitted to the risk. The lift is on a Z-only line or
        // carried by the travel legs themselves.
        double lifted_z = -1.;
        if (lift != SIZE_MAX) {
            const double z0 = before[a].z, h = lines[lift].get('Z') - z0;
            // A small island at either end: a pin, a tower, a thin wall standing on its own.
            const bool small = island(before[a + 1].x, before[a + 1].y) < m_small || island(before[b].x, before[b].y) < m_small;
            // Over an edge the previous layer left curling up: overhangs and bridges.
            bool curl = false;
            for (size_t i = a + 1; i < b && !curl; ++i)
                if (is_xy_travel(lines[i])) {
                    const double x1 = lines[i].has('X') ? lines[i].get('X') : before[i].x, y1 = lines[i].has('Y') ? lines[i].get('Y') : before[i].y;
                    const double len = std::hypot(x1 - before[i].x, y1 - before[i].y);
                    for (int k = 0, n = std::max(1, int(len)); k <= n && !curl; ++k)
                        curl = m_curl_prev.count(cell(before[i].x + (x1 - before[i].x) * k / n, before[i].y + (y1 - before[i].y) * k / n)) != 0;
                }
            lifted_z = lines[lift].get('Z');
            if (h > 0. && m_smart && (hot || small || curl)) {
                ++m_why[hot ? 0 : small ? 1 : 2];
                lifted_z = z0 + std::min(h * m_hop_gain, h + 1.);
                for (size_t i = a + 1; i < b; ++i)
                    if ((lines[i].cmd == "G1" || lines[i].cmd == "G0") && lines[i].has('Z') && lines[i].get('Z') > z0 + 1e-3)
                        out[i] = with_z(out[i], lifted_z);
                ++m_hops;
            }
        }

        if (!m_curves)
            return;
        // Curves: in the air they may swing wider; at layer height they stay within a millimetre of the path.
        const double r    = lifted_z > 0. ? m_r_air : std::min(1., m_r_air);
        const Pt     ex   = dir(before[a], lines[a]);
        const Pt     land = dir(before[b], lines[b]);
        std::vector<Pt> pts{{before[legs.front()].x, before[legs.front()].y}};
        for (size_t i : legs)
            pts.push_back({lines[i].has('X') ? lines[i].get('X') : before[i].x, lines[i].has('Y') ? lines[i].get('Y') : before[i].y});
        const Pt start = pts.front(), end = pts.back();
        // The travel must start where the extrusion ended and end where the next one starts.
        if (std::hypot(start.x - before[a + 1].x, start.y - before[a + 1].y) > 1e-3 ||
            std::hypot(end.x - before[b].x, end.y - before[b].y) > 1e-3)
            return;

        std::vector<Pt> path{start};
        bool changed = false;
        // Take-off: leave along the last extrusion direction when the first leg turns away from it by over 30°.
        Pt first = pts[1];
        double l1 = std::hypot(first.x - start.x, first.y - start.y);
        // Short legs get a smaller curve: a third of the leg, down to 0.3 mm.
        const double r1 = std::min(r, l1 / 3.);
        if (r1 >= 0.3 && (ex.x || ex.y)) {
            const Pt u{(first.x - start.x) / l1, (first.y - start.y) / l1};
            if (u.x * ex.x + u.y * ex.y < std::cos(M_PI * 30 / 180.)) {
                const Pt c{start.x + ex.x * r1, start.y + ex.y * r1};
                const Pt d{start.x + u.x * 2. * r1, start.y + u.y * 2. * r1};
                curve(path, start, c, d);
                ++m_takeoff, changed = true;
            }
        }
        for (size_t k = 1; k + 1 < pts.size(); ++k)
            path.push_back(pts[k]);
        // Landing: reach the start along the next path's first direction.
        const Pt prev = path.back();
        const double ln = std::hypot(end.x - prev.x, end.y - prev.y);
        const double r2 = std::min(r, ln / 3.);
        if (r2 >= 0.3 && (land.x || land.y)) {
            const Pt u{(end.x - prev.x) / ln, (end.y - prev.y) / ln};
            if (u.x * land.x + u.y * land.y < std::cos(M_PI * 30 / 180.)) {
                const Pt c{end.x - land.x * r2, end.y - land.y * r2};
                const Pt d{end.x - u.x * 2. * r2, end.y - u.y * 2. * r2};
                path.push_back(d);
                curve(path, d, c, end);
                ++m_land, changed = true;
            } else
                path.push_back(end);
        } else
            path.push_back(end);
        if (!changed)
            return;

        // The legs become the new polyline: the first leg's line carries all points, the others go.
        std::string legs_txt;
        const double f = lines[legs.front()].has('F') ? lines[legs.front()].get('F') : 0.;
        for (size_t k = 1; k < path.size(); ++k) {
            char buf[80];
            int  n = lifted_z > 0. && lines[legs.front()].has('Z')
                         ? std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f Z%.3f", path[k].x, path[k].y, lifted_z)
                         : std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f", path[k].x, path[k].y);
            if (k == 1 && f > 0.)
                std::snprintf(buf + n, sizeof(buf) - n, " F%.0f", f);
            legs_txt += buf;
            if (k + 1 < path.size())
                legs_txt += '\n';
        }
        // Lines between the legs (a feed change, a comment) would now sit inside the curve: they hold no motion, so
        // they move ahead of it.
        std::string between;
        for (size_t i = legs.front() + 1; i <= legs.back(); ++i)
            if (!is_xy_travel(lines[i]))
                between += out[i] + '\n';
        out[legs.front()] = between + legs_txt;
        for (size_t i = legs.front() + 1; i <= legs.back(); ++i)
            out[i] = "\x01"; // removed
    }

    bool     m_curves = false, m_smart = false, m_curly = false;
    std::set<long long> m_cells, m_curl_prev;
    size_t   m_why[3] = {0, 0, 0};
    double   m_r_air = 2., m_hot = 10., m_small = 15., m_hop_gain = 1.5;
    Position m_pos;
    size_t   m_land = 0, m_takeoff = 0, m_hops = 0;
};

} // namespace

std::unique_ptr<Module> make_glide(const Settings &s) { return std::make_unique<Glide>(s); }

} // namespace revo
