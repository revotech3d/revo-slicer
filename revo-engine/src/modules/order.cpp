// [r]evo engine – print order inside a layer.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// A run is a stretch of extrusion between two travels. Consecutive runs of one object that are walls or inner fill
// form a group, printed area by area: the walls around one hole or outline stay together and in their order, while
// these wall sets and the fill runs are put on the shortest tour. The first inner wall loop of a set may start
// anywhere, fill runs may go backwards, and fill runs that end next to each other are joined by extruding across.
// Other features keep their place and only their runs of one kind are reordered among themselves. The first and the
// last run of a layer stay where they are, as the layer change and the next layer's wipe start from them.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>

#include "../module.hpp"

namespace revo {
namespace {

struct Pt
{
    double x = 0., y = 0.;
};
double dist(const Pt &a, const Pt &b) { return len2(a.x - b.x, a.y - b.y); }

std::vector<std::string> split_lines(const std::string &s)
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

bool starts(const std::string &s, const char *p) { return s.rfind(p, 0) == 0; }
bool is_wall(const std::string &t) { return t == "Inner wall" || t == "Outer wall"; }
bool is_fill(const std::string &t) { return t == "Sparse infill" || t == "Internal solid infill"; }
bool zoned(const std::string &t) { return is_wall(t) || is_fill(t); }

struct Run
{
    size_t      pro = 0, first = 0, last = 0; // prologue start, first and last extrusion line
    Pt          a, b;
    double      x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300; // bounding box
    std::string type, object, accel;
    double      z = 0., f = 0., width = 0.45;
    bool        pure = true; // only plain extrusion lines: may be reversed or rotated
};

// A unit is placed as a whole: a wall set or one fill run.
struct Unit
{
    std::vector<size_t> runs;
    bool                rev = false;  // may go backwards (one fill run)
    bool                ring = false; // the first run is a closed loop and may start at any of its lines
    std::vector<size_t> starts;       // ring: candidate first lines
    std::vector<Pt>     pts;          // ring: their start points
    Pt                  a, b;
    Pt                  lo, hi; // box around every possible entry
    Pt                  din, dout;   // direction of the first and the last extrusion line, as sliced
    std::vector<Pt>     pdir;        // ring: direction of the line at each start point
};

struct Choice
{
    size_t unit;
    bool   flip;
    size_t rot; // index into Unit::starts, or npos
};
constexpr size_t npos = size_t(-1);

class Order final : public Module
{
public:
    Order(const Settings &s)
    {
        m_pos.relative_e = s.num("use_relative_e_distances") != 0.;
        // A belt printer's G-code is in belt coordinates: its paths are not planar layers to reorder.
        m_on      = m_pos.relative_e && s.num("wall_travel_order", 0, 1.) != 0. && s.num("path_optimization", 0, 1.) != 0. && s.num("use_firmware_retraction") == 0. &&
               s.num("belt_printer") == 0.;
        m_zones   = s.num("zone_print_order", 0, 1.) != 0.;
        m_seams   = s.num("hole_seam_shortest", 0, 1.) != 0.;
        // mm of travel a full reversal of the head is worth when ordering paths; 0 orders by distance only.
        m_turn    = s.num("order_turn_mm", 0, 0.);
        m_join    = s.num("continuous_infill", 0, 1.) != 0.;
        m_travel  = 60. * s.num("travel_speed", 0, 200.);
        m_retract = s.num("retraction_length", 0, 0.8);
        m_rspeed  = 60. * s.num("retraction_speed", 0, 30.);
        m_dspeed  = 60. * s.num("deretraction_speed", 0, 0.);
        if (m_dspeed <= 0.)
            m_dspeed = m_rspeed;
        m_rmin = s.num("retraction_minimum_travel", 0, 1.);
        m_dry  = s.num("continuous_paths", 0, 0.) != 0.;
    }
    const char *name() const override { return "order"; }
    bool        enabled() const override { return m_on; }
    std::string summary() const override
    {
        if (m_before <= 0.)
            return {};
        char buf[192];
        std::snprintf(buf, sizeof(buf), "travel between runs %.0f m -> %.0f m, %zu fill joins, %zu retractions dropped inside the part; layers reordered %zu, kept: no shorter tour %zu, not faster %zu",
                      m_before / 1000., m_after / 1000., m_joins, m_dried, m_reordered, m_kept_tour, m_kept_time);
        return buf;
    }

    std::vector<std::pair<std::string, double>> values() const override { return {{"fill_joins", double(m_joins)}}; }

    std::string process_layer(std::string gcode) override
    {
        const Position start_pos = m_pos;
        raw = split_lines(gcode);
        m_visible = gcode.find(";TYPE:Top surface") != std::string::npos || gcode.find(";TYPE:Ironing") != std::string::npos;
        L.clear();
        B.clear();
        cls.clear();
        L.reserve(raw.size());
        Position pos  = m_pos;
        bool     safe = true;
        for (const std::string &r : raw) {
            L.push_back(Line::parse(r));
            const Line &l = L.back();
            B.push_back(pos);
            char c = 'N';
            if (l.cmd == "G2" || l.cmd == "G3" || (l.cmd == "G92" && (l.has('X') || l.has('Y') || l.has('Z'))) ||
                l.cmd == "G91")
                safe = false;
            if (l.cmd == "G0" || l.cmd == "G1") {
                const bool   xy = l.has('X') || l.has('Y');
                const double de = pos.de(l);
                if (xy && de > 0.)
                    c = 'X';
                else if (xy || l.has('Z') || l.has('E'))
                    c = 'M';
            }
            cls.push_back(c);
            pos.apply(l);
        }
        m_pos = pos;
        if (!safe)
            return gcode;

        // Runs with their feature, object, acceleration and width.
        runs.clear();
        std::string type, object, accel;
        double      width = 0.45;
        size_t      last_m = npos;
        bool        in_run = false;
        for (size_t i = 0; i < L.size(); ++i) {
            if (starts(raw[i], ";TYPE:"))
                type = raw[i].substr(6);
            else if (starts(raw[i], ";WIDTH:"))
                width = std::atof(raw[i].c_str() + 7);
            if (L[i].cmd == "EXCLUDE_OBJECT_START")
                object = raw[i];
            if (L[i].cmd == "SET_VELOCITY_LIMIT" || L[i].cmd == "M204")
                accel = raw[i];
            if (cls[i] == 'M') {
                in_run = false;
                last_m = i;
            } else if (cls[i] == 'X') {
                if (!in_run) {
                    Run r;
                    r.pro    = last_m == npos ? i : last_m + 1;
                    r.first  = i;
                    r.a      = {B[i].x, B[i].y};
                    r.type   = type;
                    r.object = object;
                    r.accel  = accel;
                    r.z      = B[i].z;
                    r.f      = B[i].f;
                    r.width  = width;
                    runs.push_back(r);
                    in_run = true;
                }
                Run &r = runs.back();
                r.last = i;
                Position p = B[i];
                p.apply(L[i]);
                r.x0 = std::min({r.x0, B[i].x, p.x});
                r.y0 = std::min({r.y0, B[i].y, p.y});
                r.x1 = std::max({r.x1, B[i].x, p.x});
                r.y1 = std::max({r.y1, B[i].y, p.y});
            }
        }
        if (runs.size() < 4)
            return gcode;
        // Outer walls of this layer, for telling a travel that stays inside the part from one that crosses an edge.
        m_walls.clear();
        for (const Run &r : runs)
            if (r.type.find("Outer wall") != std::string::npos || r.type.find("Overhang wall") != std::string::npos)
                for (size_t i = r.first; i <= r.last; ++i) {
                    Position p = B[i];
                    p.apply(L[i]);
                    const Pt a{B[i].x, B[i].y}, b{p.x, p.y};
                    for (long long cx = cell_of(std::min(a.x, b.x)); cx <= cell_of(std::max(a.x, b.x)); ++cx)
                        for (long long cy = cell_of(std::min(a.y, b.y)); cy <= cell_of(std::max(a.y, b.y)); ++cy)
                            m_walls[cx * wall_row + cy].push_back({a, b});
                }
        for (Run &r : runs) {
            Position p = B[r.last];
            p.apply(L[r.last]);
            r.b = {p.x, p.y};
            for (size_t i = r.first; i <= r.last; ++i)
                if (cls[i] != 'X' || L[i].has('Z'))
                    r.pure = false;
        }

        // Groups [a, b] of runs: zoned features of one object together, any other feature only with itself.
        auto gap_ok = [&](size_t from, size_t to) {
            for (size_t i = from; i < to; ++i) {
                if (cls[i] != 'N')
                    continue;
                const std::string &c = L[i].cmd, &r = raw[i];
                // M73 (progress) only informs the display: a run may move past it.
                if (c == "SET_VELOCITY_LIMIT" || c == "M204" || c == "G1" || c == "G0" || c == "M73")
                    continue;
                if (c.empty() && !starts(r, ";LAYER") && !starts(r, ";Z:"))
                    continue;
                return false;
            }
            return true;
        };
        auto same_group = [&](const Run &p, const Run &q) {
            if (p.object != q.object || std::abs(p.z - q.z) > 1e-6)
                return false;
            if (m_zones && zoned(p.type) && zoned(q.type))
                return true;
            return p.type == q.type;
        };
        std::vector<std::pair<size_t, size_t>> groups;
        for (size_t a = 0; a < runs.size();) {
            size_t b = a;
            while (b + 1 < runs.size() && same_group(runs[b], runs[b + 1]) &&
                   (runs[b + 1].type == runs[a].type || (m_zones && zoned(runs[a].type))) &&
                   gap_ok(runs[b].last + 1, runs[b + 1].first))
                ++b;
            groups.push_back({a, b});
            a = b + 1;
        }

        // Units and their order, group by group.
        std::vector<Choice> order; // unit choices, flattened below
        units.clear();
        std::vector<std::pair<size_t, bool>> orig_flat;
        Pt from{start_pos.x, start_pos.y};
        for (auto [a, b] : groups) {
            const size_t u0 = units.size();
            for (size_t k = a; k <= b; ++k) {
                const Run &r = runs[k];
                if (is_wall(r.type) && units.size() > u0 && is_wall(runs[units.back().runs.back()].type) &&
                    nested(runs[units.back().runs.back()], r)) {
                    units.back().runs.push_back(k);
                    units.back().b = r.b;
                    units.back().dout = line_dir(B, L, r.last);
                    continue;
                }
                Unit u;
                u.runs = {k};
                u.a = r.a;
                u.b = r.b;
                u.din = line_dir(B, L, r.first);
                u.rev = r.pure && is_fill(r.type);
                u.dout = line_dir(B, L, r.last);
                units.push_back(u);
            }
            for (size_t u = u0; u < units.size(); ++u) {
                Unit     &un = units[u];
                const Run &r = runs[un.runs.front()];
                // A closed loop: its end stops short of its start by the seam gap, at most a line width.
                if (m_seams && r.pure && r.type == "Inner wall" && dist(r.a, r.b) < std::max(0.05, r.width) && r.last > r.first) {
                    const size_t n    = r.last - r.first + 1;
                    const size_t step = std::max<size_t>(1, n / 48);
                    for (size_t i = 0; i < n; i += step) {
                        un.starts.push_back(r.first + i);
                        un.pts.push_back({B[r.first + i].x, B[r.first + i].y});
                        un.pdir.push_back(line_dir(B, L, r.first + i));
                    }
                    un.ring = true;
                }
                un.lo = {std::min(un.a.x, un.b.x), std::min(un.a.y, un.b.y)};
                un.hi = {std::max(un.a.x, un.b.x), std::max(un.a.y, un.b.y)};
                for (const Pt &q : un.pts)
                    un.lo = {std::min(un.lo.x, q.x), std::min(un.lo.y, q.y)}, un.hi = {std::max(un.hi.x, q.x), std::max(un.hi.y, q.y)};
            }
            const size_t n = units.size() - u0;
            std::vector<Choice> p;
            if (n >= 3) {
                p = plan(u0, n, from, a == 0, b + 1 == runs.size());
            } else {
                for (size_t u = u0; u < units.size(); ++u)
                    p.push_back({u, false, npos});
            }
            for (const Choice &c : p)
                order.push_back(c);
            from = exit_of(order.back());
        }

        // Flatten to runs: (run, flip, first line of a rotated loop).
        struct Step
        {
            size_t run;
            bool   flip;
            size_t rot;
        };
        std::vector<Step> steps;
        for (const Choice &c : order) {
            const Unit &u = units[c.unit];
            for (size_t i = 0; i < u.runs.size(); ++i) {
                size_t rot = i == 0 && c.rot != npos ? u.starts[c.rot] : npos;
                // The next loop of a rotated wall set starts where the one before it ended.
                const Run &r = runs[u.runs[i]];
                if (i > 0 && steps.back().rot != npos && m_seams && r.pure && is_wall(r.type) && r.last > r.first &&
                    dist(r.a, r.b) < std::max(0.05, r.width)) {
                    const Pt p = {B[steps.back().rot].x, B[steps.back().rot].y};
                    double   d = dist(p, r.a);
                    for (size_t l = r.first + 1; l <= r.last; ++l)
                        if (const double e = dist(p, {B[l].x, B[l].y}); e < d)
                            d = e, rot = l;
                }
                steps.push_back({u.runs[i], c.flip, rot});
            }
        }

        auto entry = [&](const Step &s) {
            const Run &r = runs[s.run];
            return s.rot != npos ? Pt{B[s.rot].x, B[s.rot].y} : s.flip ? r.b : r.a;
        };
        auto leave = [&](const Step &s) {
            const Run &r = runs[s.run];
            return s.rot != npos ? Pt{B[s.rot].x, B[s.rot].y} : s.flip ? r.a : r.b;
        };
        double t0 = 0., t1 = 0.;
        for (size_t k = 1; k < runs.size(); ++k)
            t0 += dist(runs[k - 1].b, runs[k].a);
        for (size_t k = 1; k < steps.size(); ++k)
            t1 += dist(leave(steps[k - 1]), entry(steps[k]));
        m_before += t0;
        if (t1 >= t0 - 1e-6 || steps.size() != runs.size()) {
            m_after += t0;
            ++m_kept_tour;
            return gcode;
        }
        m_after += t1;

        // Emit. The gap before place k (lines between the runs at places k-1 and k of the old order) leads to the
        // run now at place k; its travel is rewritten when either end moved. ;TYPE and acceleration are written
        // before every run where they change.
        out.clear();
        out.reserve(raw.size() + runs.size() * 4);
        last_type.clear();
        last_accel.clear();
        for (size_t i = 0; i < runs[0].pro; ++i)
            emit(raw[i]);
        Pt cur{start_pos.x, start_pos.y};
        for (size_t k = 0; k < steps.size(); ++k) {
            const Step &s  = steps[k];
            const Run  &r  = runs[s.run];
            const Pt    to = entry(s);
            if (k > 0) {
                const size_t g0 = runs[k - 1].last + 1, g1 = runs[k].pro;
                const Step  &ps = steps[k - 1];
                const bool   moved =
                    s.run != k || ps.run != k - 1 || s.flip || ps.flip || s.rot != npos || ps.rot != npos;
                const Run &pr = runs[ps.run];
                if (m_join && is_fill(pr.type) && pr.type == r.type && dist(cur, to) <= 3. * r.width &&
                    dist(cur, to) > 1e-4 && gap_neutral(g0, g1) && line_inside_fill(pr, r)) {
                    // Extrude across instead of travelling: same flow as the run it leads into.
                    const size_t i  = s.flip ? r.last : r.first;
                    Position     p  = B[i];
                    p.apply(L[i]);
                    const double len = len2(p.x - B[i].x, p.y - B[i].y);
                    const double epm = len > 1e-6 ? B[i].de(L[i]) / len : 0.;
                    char         buf[128];
                    std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f E%.5f F%.0f", to.x, to.y, epm * dist(cur, to),
                                  r.f > 0. ? r.f : pr.f);
                    emit(buf);
                    ++m_joins;
                } else if (!moved) {
                    for (size_t i = g0; i < g1; ++i)
                        if (!starts(raw[i], ";TYPE:"))
                            emit(raw[i]);
                } else {
                    rewrite_gap(g0, g1, cur, to);
                }
            }
            if (r.type != last_type)
                emit(";TYPE:" + r.type);
            bool has_f = false;
            for (size_t i = r.pro; i < r.first; ++i) {
                if (starts(raw[i], ";TYPE:"))
                    continue;
                emit(raw[i]);
                if ((L[i].cmd == "G1" || L[i].cmd == "G0") && L[i].has('F'))
                    has_f = true;
            }
            if (!r.accel.empty() && r.accel != last_accel)
                emit(r.accel);
            char buf[128];
            if (s.rot != npos) {
                std::snprintf(buf, sizeof(buf), "G1 F%.0f", B[s.rot].f > 0. ? B[s.rot].f : r.f);
                emit(buf);
                for (size_t i = s.rot; i <= r.last; ++i)
                    emit(raw[i]);
                for (size_t i = r.first; i < s.rot; ++i)
                    emit(raw[i]);
                cur = to;
            } else if (!s.flip) {
                if (!has_f && !L[r.first].has('F')) {
                    std::snprintf(buf, sizeof(buf), "G1 F%.0f", r.f);
                    emit(buf);
                }
                for (size_t i = r.first; i <= r.last; ++i)
                    emit(raw[i]);
                cur = r.b;
            } else {
                double f = -1.;
                for (size_t i = r.last + 1; i-- > r.first;) {
                    Position after = B[i];
                    after.apply(L[i]);
                    if (after.f != f)
                        std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f E%.5f F%.0f", B[i].x, B[i].y, B[i].de(L[i]),
                                      after.f);
                    else
                        std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f E%.5f", B[i].x, B[i].y, B[i].de(L[i]));
                    f = after.f;
                    emit(buf);
                }
                cur = r.a;
            }
        }
        // After the last run: restore the type and acceleration the old order left, then the tail.
        if (runs.back().type != last_type)
            emit(";TYPE:" + runs.back().type);
        for (size_t i = runs.back().last + 1; i < raw.size(); ++i)
            emit(raw[i]);

        std::string s;
        s.reserve(gcode.size() + gcode.size() / 50);
        for (size_t k = 0; k < out.size(); ++k) {
            s += out[k];
            if (k + 1 < out.size())
                s += '\n';
        }
        // The tour counts travel only; the time with accelerations decides (many short runs can cost more).
        if (estimate_seconds(s) >= estimate_seconds(gcode)) {
            m_after += t0 - t1;
            ++m_kept_time;
            return gcode;
        }
        ++m_reordered;
        return s;
    }

private:
    // Layer data while processing.
    std::vector<std::string> raw, out;
    std::vector<Line>        L;
    std::vector<Position>    B;
    std::vector<char>        cls;
    std::vector<Run>         runs;
    std::vector<Unit>        units;
    std::string              last_type, last_accel;

    void emit(const std::string &line)
    {
        if (starts(line, ";TYPE:"))
            last_type = line.substr(6);
        else if (starts(line, "SET_VELOCITY_LIMIT") || starts(line, "M204"))
            last_accel = line;
        out.push_back(line);
    }

    // q lies inside p, or p inside q, with walls at most 2.5 mm apart: one wall set.
    static bool nested(const Run &p, const Run &q)
    {
        const double m = 2.5;
        auto in = [&](const Run &i, const Run &o) {
            return i.x0 >= o.x0 - 1e-3 && i.y0 >= o.y0 - 1e-3 && i.x1 <= o.x1 + 1e-3 && i.y1 <= o.y1 + 1e-3 &&
                   i.x0 - o.x0 <= m && i.y0 - o.y0 <= m && o.x1 - i.x1 <= m && o.y1 - i.y1 <= m;
        };
        return in(p, q) || in(q, p);
    }

    // The fill runs are close: the joining line stays inside both their boxes, grown by a width.
    bool line_inside_fill(const Run &p, const Run &q) const
    {
        const double w = std::max(p.width, q.width);
        return !(p.x1 + w < q.x0 || q.x1 + w < p.x0 || p.y1 + w < q.y0 || q.y1 + w < p.y0);
    }

    // The gap's motion cancels out: retraction and deretraction match, no change of height.
    bool gap_neutral(size_t g0, size_t g1) const
    {
        double e = 0.;
        for (size_t i = g0; i < g1; ++i) {
            if (cls[i] == 'M')
                e += B[i].de(L[i]);
            if (cls[i] == 'N' && L[i].cmd != "G1" && L[i].cmd != "SET_VELOCITY_LIMIT" && L[i].cmd != "M204" && L[i].cmd != "M73" &&
                !L[i].cmd.empty())
                return false;
        }
        Position end = B[g1 > 0 ? g1 - 1 : 0];
        if (g1 > g0)
            end.apply(L[g1 - 1]);
        return std::abs(e) < 1e-4 && (g1 == g0 || std::abs(end.z - B[g0].z) < 1e-6);
    }

    Pt exit_of(const Choice &c) const
    {
        const Unit &u = units[c.unit];
        // A rotated wall set ends near its start: the loops after the first follow it, at most 2.5 mm apart.
        if (c.rot != npos)
            return u.pts[c.rot];
        return c.flip ? u.a : u.b;
    }
    Pt entry_of(const Choice &c) const
    {
        const Unit &u = units[c.unit];
        if (c.rot != npos)
            return u.pts[c.rot];
        return c.flip ? u.b : u.a;
    }
    static Pt line_dir(const std::vector<Position> &B, const std::vector<Line> &L, size_t i)
    {
        Position p = B[i];
        p.apply(L[i]);
        const double dx = p.x - B[i].x, dy = p.y - B[i].y, n = len2(dx, dy);
        return n > 1e-6 ? Pt{dx / n, dy / n} : Pt{};
    }
    Pt entry_dir(const Choice &c) const
    {
        const Unit &u = units[c.unit];
        if (c.rot != npos)
            return u.pdir[c.rot];
        return c.flip ? Pt{-u.dout.x, -u.dout.y} : u.din;
    }
    Pt exit_dir(const Choice &c) const
    {
        const Unit &u = units[c.unit];
        if (c.rot != npos)
            return u.pdir[c.rot]; // a rotated loop ends next to its start, heading the same way
        return c.flip ? Pt{-u.din.x, -u.din.y} : u.dout;
    }
    // How much a corner of the head costs, in mm of travel: 0 straight on, m_turn for a full reversal.
    double turn(const Pt &u, const Pt &v) const
    {
        if (m_turn <= 0. || (!u.x && !u.y) || (!v.x && !v.y))
            return 0.;
        return m_turn * (1. - (u.x * v.x + u.y * v.y)) / 2.;
    }
    // A link from point p, leaving along dp, into choice c: its length plus the corners at both ends.
    double link(const Pt &p, const Pt &dp, const Choice &c) const
    {
        const Pt     q = entry_of(c);
        const double d = dist(p, q);
        if (m_turn <= 0.)
            return d;
        if (d < 1e-6)
            return turn(dp, entry_dir(c));
        const Pt t{(q.x - p.x) / d, (q.y - p.y) / d};
        return d + turn(dp, t) + turn(t, entry_dir(c));
    }
    // Best way into unit u from p: plain, backwards or at a point of its loop.
    Choice best_entry(size_t u, const Pt &p, double &d, const Pt &dp = {}) const
    {
        const Unit &un = units[u];
        Choice      c{u, false, npos};
        d = link(p, dp, c);
        if (un.rev)
            if (const double e = link(p, dp, {u, true, npos}); e < d)
                d = e, c.flip = true;
        if (un.ring)
            for (size_t i = 0; i < un.pts.size(); ++i)
                if (const double e = link(p, dp, {u, false, i}); e < d)
                    d = e, c = {u, false, i};
        return c;
    }

    // Greedy nearest, then Or-opt moves of chains of 1–3 units with their entries held.
    std::vector<Choice> plan(size_t u0, size_t n, Pt start, bool pin_first, bool pin_last) const
    {
        std::vector<Choice> ord;
        std::vector<bool>   used(n, false);
        Pt                  pos = start, pdir{};
        if (pin_first) {
            ord.push_back({u0, false, npos});
            used[0] = true;
            pos     = units[u0].b;
        }
        if (pin_last)
            used[n - 1] = true;
        for (;;) {
            double best = 1e300;
            Choice bc{npos, false, npos};
            for (size_t i = 0; i < n; ++i) {
                if (used[i])
                    continue;
                // No entry of a unit is nearer than its box: skip the loop's starts when the box is already too far.
                const Unit  &un = units[u0 + i];
                const double bx = std::max({0., un.lo.x - pos.x, pos.x - un.hi.x});
                const double by = std::max({0., un.lo.y - pos.y, pos.y - un.hi.y});
                if (bx >= best || by >= best || len2(bx, by) >= best)
                    continue;
                double       d;
                const Choice c = best_entry(u0 + i, pos, d, pdir);
                if (d < best)
                    best = d, bc = c;
            }
            if (bc.unit == npos)
                break;
            used[bc.unit - u0] = true;
            ord.push_back(bc);
            pos  = exit_of(bc);
            pdir = exit_dir(bc);
        }
        if (pin_last)
            ord.push_back({u0 + n - 1, false, npos});

        const size_t lo = pin_first ? 1 : 0, hi_pin = pin_last ? 1 : 0;
        auto         pt_out = [&](size_t k) { return k == 0 ? start : exit_of(ord[k - 1]); };
        for (int pass = 0; pass < 4; ++pass) {
            bool improved = false;
            for (size_t len = 1; len <= 3; ++len)
                for (size_t i = lo; i + len + hi_pin <= ord.size(); ++i) {
                    const size_t j        = i + len;
                    const Pt     prev     = pt_out(i);
                    const Pt     cin      = entry_of(ord[i]);
                    const Pt     cout     = exit_of(ord[j - 1]);
                    const bool   has_next = j < ord.size();
                    const Pt     next     = has_next ? entry_of(ord[j]) : Pt{};
                    const double removed  = dist(prev, cin) + (has_next ? dist(cout, next) - dist(prev, next) : 0.);
                    double       best     = 1e-6;
                    size_t       bk       = npos;
                    const size_t k0 = std::max(lo, i > 60 ? i - 60 : size_t(0));
                    const size_t k1 = std::min(ord.size() - hi_pin, j + 60);
                    for (size_t k = k0; k <= k1; ++k) {
                        if (k >= i && k <= j)
                            continue;
                        const Pt     p     = pt_out(k);
                        const bool   hn    = k < ord.size();
                        const Pt     q     = hn ? entry_of(ord[k]) : Pt{};
                        const double added = dist(p, cin) + (hn ? dist(cout, q) - dist(p, q) : 0.);
                        if (removed - added > best)
                            best = removed - added, bk = k;
                    }
                    if (bk != npos) {
                        std::vector<Choice> chain(ord.begin() + i, ord.begin() + j);
                        ord.erase(ord.begin() + i, ord.begin() + j);
                        const size_t at = bk > i ? bk - len : bk;
                        ord.insert(ord.begin() + at, chain.begin(), chain.end());
                        improved = true;
                    }
                }
            if (!improved)
                break;
        }
        two_opt(ord, start, lo, ord.size() - hi_pin);
        // With the order settled, each unit picks again its direction or loop start for gentler corners: the link
        // in and the link out both count.
        if (m_turn > 0.)
            for (size_t k = lo; k < ord.size() - hi_pin; ++k) {
                const Pt   p  = k == 0 ? start : exit_of(ord[k - 1]);
                const Pt   dp = k == 0 ? Pt{} : exit_dir(ord[k - 1]);
                const bool hn = k + 1 < ord.size();
                auto cost = [&](const Choice &c) { return link(p, dp, c) + (hn ? link(exit_of(c), exit_dir(c), ord[k + 1]) : 0.); };
                const Unit &un = units[ord[k].unit];
                Choice best = ord[k];
                double bc   = cost(best);
                std::vector<Choice> alts{{ord[k].unit, false, npos}};
                if (un.rev)
                    alts.push_back({ord[k].unit, true, npos});
                for (size_t i = 0; un.ring && i < un.pts.size(); ++i)
                    alts.push_back({ord[k].unit, false, i});
                for (const Choice &c : alts)
                    if (const double v = cost(c); v < bc - 1e-6)
                        bc = v, best = c;
                ord[k] = best;
            }
        return ord;
    }

    // Reverses stretches [i, j) of the tour while that shortens it, which undoes the crossings and the long jumps the
    // greedy start leaves behind. A reversed unit goes backwards when it may; a loop keeps its start point.
    void two_opt(std::vector<Choice> &ord, const Pt &start, size_t lo, size_t hi) const
    {
        auto out_at = [&](const std::vector<Choice> &o, size_t k) { return k == 0 ? start : exit_of(o[k - 1]); };
        auto flipped = [&](Choice c) {
            if (units[c.unit].rev)
                c.flip = !c.flip;
            return c;
        };
        std::vector<Choice> seg;
        for (int pass = 0; pass < 8; ++pass) {
            bool improved = false;
            for (size_t i = lo; i + 1 < hi; ++i) {
                const size_t jmax = std::min(hi, i + 250);
                const Pt     p    = out_at(ord, i);
                // Links inside the stretch [i, j), as printed and reversed, grown with j.
                double inner_old = 0., inner_new = 0.;
                for (size_t j = i + 2; j <= jmax; ++j) {
                    inner_old += dist(exit_of(ord[j - 2]), entry_of(ord[j - 1]));
                    inner_new += dist(exit_of(flipped(ord[j - 1])), entry_of(flipped(ord[j - 2])));
                    const bool   hn    = j < ord.size();
                    const Choice first = flipped(ord[j - 1]), last = flipped(ord[i]);
                    const double old_c = dist(p, entry_of(ord[i])) + inner_old +
                                         (hn ? dist(exit_of(ord[j - 1]), entry_of(ord[j])) : 0.);
                    const double new_c = dist(p, entry_of(first)) + inner_new +
                                         (hn ? dist(exit_of(last), entry_of(ord[j])) : 0.);
                    if (new_c < old_c - 1e-3) {
                        seg.clear();
                        for (size_t k = j; k-- > i;)
                            seg.push_back(flipped(ord[k]));
                        std::copy(seg.begin(), seg.end(), ord.begin() + i);
                        improved = true;
                        break; // the sums above describe the old order
                    }
                }
            }
            if (!improved)
                break;
        }
    }

    // Copies the gap [from, to) with its travel aimed at `to_pt`: wipe moves become a retraction in place, the
    // travel moves become one, a retraction is added when the gap had none and the travel is long.
    void rewrite_gap(size_t from, size_t to, const Pt &from_pt, const Pt &to_pt)
    {
        bool   retracted = false, wipe = false, travelled = false;
        double wipe_e    = 0.;
        size_t deretract = to;
        for (size_t i = from; i < to; ++i) {
            if (cls[i] == 'M' && !L[i].has('X') && !L[i].has('Y') && !L[i].has('Z') && B[i].de(L[i]) > 0.)
                deretract = i;
            if (cls[i] == 'M' && !L[i].has('X') && !L[i].has('Y') && B[i].de(L[i]) < 0.)
                retracted = true;
        }
        // A travel that stays inside the part needs no retraction: it oozes onto what is printed anyway.
        const bool inside = !crosses_wall(pull(from_pt, to_pt), pull(to_pt, from_pt));
        const bool add = !retracted && dist(from_pt, to_pt) > std::max(2., m_rmin) && !inside;
        // With continuous paths the slicer's own retraction, wipe and lift go too, unless a surface someone sees is
        // printed on this layer.
        const bool dry = m_dry && retracted && inside && !m_visible;
        if (dry)
            ++m_dried;
        char       buf[128];
        if (add) {
            std::snprintf(buf, sizeof(buf), "G1 E-%.3f F%.0f", m_retract, m_rspeed);
            emit(buf);
        }
        for (size_t i = from; i < to; ++i) {
            const std::string &r = raw[i];
            if (starts(r, ";TYPE:"))
                continue;
            if (starts(r, ";WIPE_START")) {
                wipe = true;
                continue;
            }
            if (starts(r, ";WIPE_END")) {
                wipe = false;
                if (wipe_e < 0.) {
                    std::snprintf(buf, sizeof(buf), "G1 E%.5f F%.0f", wipe_e, m_rspeed);
                    emit(buf);
                }
                wipe_e = 0.;
                continue;
            }
            if (wipe) {
                if (cls[i] == 'M' && !dry)
                    wipe_e += B[i].de(L[i]);
                continue;
            }
            if (dry && cls[i] == 'M' && !L[i].has('X') && !L[i].has('Y') && (L[i].has('E') || L[i].has('Z')))
                continue;
            if (i == deretract && !travelled) {
                std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f F%.0f", to_pt.x, to_pt.y, m_travel);
                emit(buf);
                travelled = true;
            }
            if (cls[i] == 'M' && (L[i].has('X') || L[i].has('Y'))) {
                if (!travelled) {
                    if (L[i].has('Z') && !dry)
                        std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f Z%.3f F%.0f", to_pt.x, to_pt.y,
                                      B[i].z + B[i].dz(L[i]), m_travel);
                    else
                        std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f F%.0f", to_pt.x, to_pt.y, m_travel);
                    emit(buf);
                    travelled = true;
                }
                continue;
            }
            emit(r);
        }
        if (!travelled) {
            std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f F%.0f", to_pt.x, to_pt.y, m_travel);
            emit(buf);
        }
        if (add) {
            std::snprintf(buf, sizeof(buf), "G1 E%.3f F%.0f", m_retract, m_dspeed);
            emit(buf);
        }
    }

    static constexpr double    wall_cell = 5.;
    static constexpr long long wall_row  = 1000003LL;
    static long long           cell_of(double v) { return (long long) std::floor(v / wall_cell); }
    std::unordered_map<long long, std::vector<std::pair<Pt, Pt>>> m_walls;

    // A path's end sits on its wall: the travel is tested from 0.3 mm off it.
    static Pt pull(const Pt &a, const Pt &b)
    {
        const double l = dist(a, b);
        return l < 0.7 ? a : Pt{a.x + (b.x - a.x) / l * 0.3, a.y + (b.y - a.y) / l * 0.3};
    }

    // Does the straight travel a-b cross an outer wall of this layer?
    bool crosses_wall(const Pt &a, const Pt &b) const
    {
        auto side = [](const Pt &p, const Pt &q, const Pt &r) { return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x); };
        const double len = dist(a, b);
        const int    n   = std::max(1, int(std::ceil(len / (0.5 * wall_cell))));
        long long    last = -1;
        for (int k = 0; k <= n; ++k) {
            const Pt        p{a.x + (b.x - a.x) * k / n, a.y + (b.y - a.y) * k / n};
            const long long key = cell_of(p.x) * wall_row + cell_of(p.y);
            if (key == last)
                continue;
            last = key;
            auto it = m_walls.find(key);
            if (it == m_walls.end())
                continue;
            for (const auto &[c, d] : it->second) {
                const double d1 = side(a, b, c), d2 = side(a, b, d), d3 = side(c, d, a), d4 = side(c, d, b);
                if (((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0)))
                    return true;
            }
        }
        return false;
    }

    size_t   m_reordered = 0, m_kept_tour = 0, m_kept_time = 0;
    bool     m_on = false, m_zones = true, m_seams = true, m_join = true;
    double   m_turn = 0.;
    double   m_travel = 12000., m_retract = 0.8, m_rspeed = 1800., m_dspeed = 1800., m_rmin = 1.;
    double   m_before = 0., m_after = 0.;
    size_t   m_joins = 0, m_dried = 0;
    bool     m_dry = false, m_visible = false;
    Position m_pos;
};

} // namespace

std::unique_ptr<Module> make_order(const Settings &s) { return std::make_unique<Order>(s); }

} // namespace revo
