// [r]evo engine – link: one continuous line where the next path starts right next to where the last one ended.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// From an inner wall to the outer wall around it, or between neighbouring paths, the slicer travels a fraction of a
// millimetre: it stops extruding, often retracts, moves and starts again. Where the next path begins within
// `link_max_gap` line widths of the end of the last one, on the same height and with nothing but the travel in
// between, the travel is printed instead at half the flow of the path before it: the nozzle never stops. The half
// flow keeps the short link from adding material where the two paths already overlap.
//
// A longer travel that stays inside the part, crossing no outer wall of the layer, keeps its moves but loses its
// retraction, wipe and lift: whatever oozes lands inside the part, where the next paths cover it.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../module.hpp"

namespace revo {
namespace {

constexpr double link_flow = 0.5;

class Link : public Module
{
public:
    explicit Link(const Settings &s)
    {
        m_on  = s.num("continuous_paths", 0, 0.) != 0. && s.num("use_relative_e_distances") != 0. &&
               s.num("belt_printer", 0, 0.) == 0. && s.num("spiral_mode", 0, 0.) == 0.;
        m_gap = std::clamp(s.num("link_max_gap", 0, 1.5), 0.5, 4.);
        m_pos.relative_e = true;
    }
    const char *name() const override { return "link"; }
    bool        enabled() const override { return m_on; }

    std::string process_layer(std::string gcode) override
    {
        std::vector<std::string> raw;
        for (size_t p = 0; p <= gcode.size();) {
            size_t q = gcode.find('\n', p);
            if (q == std::string::npos)
                q = gcode.size();
            raw.push_back(gcode.substr(p, q - p));
            p = q + 1;
        }
        const bool nl = !gcode.empty() && gcode.back() == '\n';
        if (nl && !raw.empty() && raw.back().empty())
            raw.pop_back();
        std::vector<Line>     L;
        std::vector<Position> B;
        Position              pos = m_pos;
        for (const std::string &r : raw) {
            L.push_back(Line::parse(r));
            B.push_back(pos);
            pos.apply(L.back());
        }
        m_pos = pos;

        // Outer walls of the layer, as segments in a coarse grid.
        m_walls.clear();
        {
            bool outer = false;
            for (size_t i = 0; i < raw.size(); ++i) {
                if (raw[i].rfind(";TYPE:", 0) == 0)
                    outer = raw[i].compare(6, std::string::npos, "Outer wall") == 0;
                if (outer && is_ext(L[i], B[i])) {
                    Position e = B[i];
                    e.apply(L[i]);
                    add_wall({B[i].x, B[i].y}, {e.x, e.y});
                }
            }
        }
        std::vector<char> drop(raw.size(), 0);
        std::vector<std::string> before(raw.size()); // a link printed just before line i
        std::vector<std::string> instead(raw.size()); // a dropped line's replacement
        double width = 0.5;
        std::vector<std::string> types(raw.size());
        std::string              cur;
        size_t last  = SIZE_MAX; // last extrusion line
        for (size_t i = 0; i < raw.size(); ++i) {
            if (raw[i].rfind(";WIDTH:", 0) == 0)
                width = std::atof(raw[i].c_str() + 7);
            if (raw[i].rfind(";TYPE:", 0) == 0)
                cur = raw[i].substr(6);
            types[i] = cur;
            if (!is_ext(L[i], B[i]))
                continue;
            if (last != SIZE_MAX && i > last + 1) {
                Position end = B[last];
                end.apply(L[last]);
                const double d = len2(B[i].x - end.x, B[i].y - end.y);
                if (d > 1e-3 && d <= m_gap * width && std::abs(B[i].z - end.z) < 1e-6 && only_travel(last + 1, i, L, B, raw)) {
                    const double run = len2(B[last].dx(L[last]), B[last].dy(L[last]));
                    const double epm = run > 1e-6 ? B[last].de(L[last]) / run : 0.;
                    for (size_t k = last + 1; k < i; ++k)
                        if (is_move(L[k]) && (L[k].has('X') || L[k].has('Y') || L[k].has('E') || L[k].has('Z')))
                            drop[k] = 1;
                    char buf[96];
                    std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f E%.5f F%.0f ; revo: link", B[i].x, B[i].y,
                                  d * epm * link_flow, B[i].f);
                    before[i] = buf;
                    ++m_links;
                } else if (d > m_gap * width && std::abs(B[i].z - end.z) < 1e-6 && !top(types, last) && !top(types, i) &&
                           only_travel(last + 1, i, L, B, raw)) {
                    // Retraction, wipe and lift go; the XY travel stays. A travel line that also moves Z is left alone.
                    bool plain = true, any = false;
                    // The travel as the slicer routed it, around the holes: every leg must stay off the outer walls.
                    P    at{end.x, end.y};
                    bool clear = plain;
                    for (size_t k = last + 1; k <= i && clear; ++k) {
                        const bool leg = k == i || (is_move(L[k]) && (L[k].has('X') || L[k].has('Y')) &&
                                                    raw[k].find(";WIPE") == std::string::npos && B[k].de(L[k]) >= 0.);
                        if (!leg)
                            continue;
                        Position nx = B[k];
                        if (k < i)
                            nx.apply(L[k]);
                        const P to = k == i ? P{B[i].x, B[i].y} : P{nx.x, nx.y};
                        if (crosses_wall(at, to, at.x == end.x && at.y == end.y, k == i))
                            clear = false;
                        at = to;
                    }
                    if (clear) {
                        for (size_t k = last + 1; k < i; ++k) {
                            if (!is_move(L[k]))
                                continue;
                            if (L[k].has('E') || (L[k].has('Z') && !L[k].has('X') && !L[k].has('Y'))) {
                                drop[k] = any = 1;
                            } else if (L[k].has('Z')) {
                                // A travel leg with the lift in it: the leg stays, the lift goes.
                                Position nx = B[k];
                                nx.apply(L[k]);
                                char b[64];
                                std::snprintf(b, sizeof(b), "G1 X%.3f Y%.3f F%.0f", nx.x, nx.y, nx.f);
                                instead[k] = b;
                                drop[k] = any = 1;
                            }
                        }
                        if (any) {
                            // The last travel line carries the target: wipe moves dropped before it leave no gap.
                            before[i] = buf_travel(B[i]);
                            ++m_dry;
                        }
                    }
                }
            }
            last = i;
        }
        if (m_links + m_dry == m_seen)
            return gcode;
        m_seen = m_links + m_dry;
        std::string out;
        out.reserve(gcode.size());
        for (size_t i = 0; i < raw.size(); ++i) {
            if (!before[i].empty())
                (out += before[i]) += '\n';
            if (drop[i]) {
                if (!instead[i].empty())
                    (out += instead[i]) += '\n';
                continue;
            }
            out += raw[i];
            if (i + 1 < raw.size() || nl)
                out += '\n';
        }
        return out;
    }

    std::string summary() const override
    {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%zu travels printed as links, %zu inside the part without retraction", m_links, m_dry);
        return buf;
    }
    std::vector<std::pair<std::string, double>> values() const override { return {{"links", double(m_links)}, {"dry_travels", double(m_dry)}}; }

private:
    static bool is_move(const Line &l) { return l.cmd == "G1" || l.cmd == "G0"; }
    static bool is_ext(const Line &l, const Position &p) { return is_move(l) && (l.has('X') || l.has('Y')) && p.de(l) > 0.; }

    // Between two paths only travel, retraction and its undoing, wipe, feed rate, acceleration and comments: the
    // filament ends where it started and the height does not change for good.
    static bool only_travel(size_t a, size_t b, const std::vector<Line> &L, const std::vector<Position> &B,
                            const std::vector<std::string> &raw)
    {
        double e = 0.;
        for (size_t k = a; k < b; ++k) {
            const Line &l = L[k];
            if (l.cmd.empty())
                continue;
            if (is_move(l)) {
                if ((l.has('X') || l.has('Y')) && B[k].de(l) > 0. && raw[k].find(";WIPE") == std::string::npos)
                    return false;
                e += B[k].de(l);
                continue;
            }
            if (l.cmd == "M204" || l.cmd == "SET_VELOCITY_LIMIT" || l.cmd == "M73")
                continue;
            return false;
        }
        return std::abs(e) < 1e-4;
    }

    static bool top(const std::vector<std::string> &t, size_t i)
    {
        return t[i] == "Top surface" || t[i] == "Ironing" || t[i] == "Bottom surface";
    }
    static std::string buf_travel(const Position &p)
    {
        char b[64];
        std::snprintf(b, sizeof(b), "G1 X%.3f Y%.3f F%.0f", p.x, p.y, p.f);
        return b;
    }

    struct P { double x, y; };
    static constexpr double cell = 5.;
    static long long key(long long cx, long long cy) { return cx * 1000003LL + cy; }
    void add_wall(P a, P b)
    {
        const long long x0 = (long long)std::floor(std::min(a.x, b.x) / cell), x1 = (long long)std::floor(std::max(a.x, b.x) / cell);
        const long long y0 = (long long)std::floor(std::min(a.y, b.y) / cell), y1 = (long long)std::floor(std::max(a.y, b.y) / cell);
        for (long long cx = x0; cx <= x1; ++cx)
            for (long long cy = y0; cy <= y1; ++cy)
                m_walls[key(cx, cy)].push_back({a, b});
    }
    // Does the travel leg a-b cross an outer wall? Ends that sit on a wall (where a path ends or starts) are pulled in by 0.3 mm.
    bool crosses_wall(P a, P b, bool pull_a = true, bool pull_b = true) const
    {
        const double l = len2(b.x - a.x, b.y - a.y);
        if (l < 0.7)
            return false;
        const double ux = (b.x - a.x) / l * 0.3, uy = (b.y - a.y) / l * 0.3;
        if (pull_a)
            a = {a.x + ux, a.y + uy};
        if (pull_b)
            b = {b.x - ux, b.y - uy};
        auto side = [](P p, P q, P r) { return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x); };
        const long long x0 = (long long)std::floor(std::min(a.x, b.x) / cell), x1 = (long long)std::floor(std::max(a.x, b.x) / cell);
        const long long y0 = (long long)std::floor(std::min(a.y, b.y) / cell), y1 = (long long)std::floor(std::max(a.y, b.y) / cell);
        for (long long cx = x0; cx <= x1; ++cx)
            for (long long cy = y0; cy <= y1; ++cy) {
                auto it = m_walls.find(key(cx, cy));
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

    std::unordered_map<long long, std::vector<std::pair<P, P>>> m_walls;
    size_t   m_dry = 0;
    bool     m_on = false;
    double   m_gap = 1.5;
    Position m_pos;
    size_t   m_links = 0, m_seen = 0;
};

} // namespace

std::unique_ptr<Module> make_link(const Settings &s) { return std::make_unique<Link>(s); }

} // namespace revo
