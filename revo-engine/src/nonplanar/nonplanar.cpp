// [r]evo engine – non-planar layers: puts the G-code of the flattened object back on its curved layers.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// G0/G1 moves above the flat base are split into pieces of at most 1 mm; each piece gets the Z of the curved layer
// (plus any lift) and its extrusion is scaled by the local layer thickness. The nozzle outline is checked against
// everything printed so far: travels that would hit the print are lifted over it, extrusions that would are counted.
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "../module.hpp"
#include "field.hpp"

namespace revo {
namespace {

using nonplanar::Field;
using nonplanar::kEps;
using nonplanar::V2;

struct GLine
{
    std::string_view cmd, comment;
    bool             has[128]{};
    double           val[128]{};
    bool             has_axis(char c) const { return has[int(c)]; }
};

GLine parse_line(std::string_view line)
{
    GLine  out;
    size_t semi = line.find(';');
    if (semi != std::string_view::npos) {
        out.comment = line.substr(semi + 1);
        line        = line.substr(0, semi);
    }
    size_t pos = line.find_first_not_of(" \t");
    if (pos == std::string_view::npos)
        return out;
    size_t end = line.find_first_of(" \t", pos);
    out.cmd    = line.substr(pos, end == std::string_view::npos ? std::string_view::npos : end - pos);
    while (end != std::string_view::npos) {
        pos = line.find_first_not_of(" \t", end);
        if (pos == std::string_view::npos)
            break;
        end                   = line.find_first_of(" \t", pos);
        std::string_view word = line.substr(pos, end == std::string_view::npos ? std::string_view::npos : end - pos);
        const char       axis = word[0];
        if (word.size() > 1 && axis > 0 && std::string_view("XYZEFIJR").find(axis) != std::string_view::npos) {
            out.has[int(axis)] = true;
            out.val[int(axis)] = std::strtod(std::string(word.substr(1)).c_str(), nullptr);
        }
    }
    return out;
}

class Clearance
{
public:
    explicit Clearance(std::vector<V2> shape, double cell = 0.5) : m_cell(cell)
    {
        shape.erase(std::remove_if(shape.begin(), shape.end(), [](const V2 &p) { return p.x <= kEps || p.y < 0.; }), shape.end());
        if (shape.empty())
            return;
        std::sort(shape.begin(), shape.end(), [](const V2 &a, const V2 &b) { return a.x < b.x; });
        shape.insert(shape.begin(), V2{0., 0.});
        m_shape    = shape;
        m_reach_mm = shape.back().x;
    }
    bool   empty() const { return m_shape.empty(); }
    // Forget what was printed: Belt Sequential moves every finished piece away before the next one.
    void   clear() { m_blocks.clear(); }
    double min_tip_z(const V2 &p) const
    {
        // The printed tops are kept in blocks of B x B cells with the block's highest top. A block whose top,
        // less the clearance at its nearest cell, cannot raise what is already needed is skipped, so a long
        // part does not cost a look at every cell in reach for every millimetre printed.
        double    need = -std::numeric_limits<double>::infinity();
        const int i0 = cell_of(p.x), j0 = cell_of(p.y);
        const int n  = int(std::ceil(m_reach_mm / m_cell));
        struct Cand { int64_t k; int bi, bj; double bound; };
        std::vector<Cand> cands;
        for (int bj = floor_div(j0 - n, B); bj <= floor_div(j0 + n, B); ++bj)
            for (int bi = floor_div(i0 - n, B); bi <= floor_div(i0 + n, B); ++bi) {
                auto it = m_blocks.find(key(bi, bj));
                if (it == m_blocks.end())
                    continue;
                const int    dx = std::max({bi * B - i0, 0, i0 - (bi * B + B - 1)});
                const int    dy = std::max({bj * B - j0, 0, j0 - (bj * B + B - 1)});
                const double d  = m_cell * len2(double(dx), double(dy));
                if (d > m_reach_mm)
                    continue;
                cands.push_back({it->first, bi, bj, it->second.max - z_at(d)});
            }
        std::sort(cands.begin(), cands.end(), [](const Cand &a, const Cand &b) { return a.bound > b.bound; });
        for (const Cand &c : cands) {
            if (c.bound <= need)
                break;
            const Block &b = m_blocks.at(c.k);
            for (int y = 0; y < B; ++y)
                for (int x = 0; x < B; ++x) {
                    const double top = b.top[y * B + x];
                    if (top <= need)
                        continue;
                    const double d = m_cell * len2(double(c.bi * B + x - i0), double(c.bj * B + y - j0));
                    if (d <= m_reach_mm)
                        need = std::max(need, top - z_at(d));
                }
        }
        return need;
    }
    void printed(const V2 &p, double z)
    {
        const int i = cell_of(p.x), j = cell_of(p.y);
        const int bi = floor_div(i, B), bj = floor_div(j, B);
        Block    &b  = m_blocks.try_emplace(key(bi, bj)).first->second;
        double   &t  = b.top[(j - bj * B) * B + (i - bi * B)];
        t            = std::max(t, z);
        b.max        = std::max(b.max, z);
    }

private:
    static constexpr int B = 16;
    struct Block
    {
        double                 max = -std::numeric_limits<double>::infinity();
        std::array<double, B * B> top;
        Block() { top.fill(-std::numeric_limits<double>::infinity()); }
    };
    int        cell_of(double v) const { return int(std::floor(v / m_cell + 0.5)); }
    static int floor_div(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
    double     z_at(double d) const
    {
        for (size_t i = 1; i < m_shape.size(); ++i)
            if (d <= m_shape[i].x) {
                const double t = (d - m_shape[i - 1].x) / std::max(kEps, m_shape[i].x - m_shape[i - 1].x);
                return m_shape[i - 1].y + t * (m_shape[i].y - m_shape[i - 1].y);
            }
        return m_shape.back().y;
    }
    double                             m_cell;
    double                             m_reach_mm = 0.;
    std::vector<V2>                    m_shape;
    std::unordered_map<int64_t, Block> m_blocks;
    static int64_t key(int i, int j) { return (int64_t(i) << 32) ^ int64_t(uint32_t(j)); }
};

std::string header_value(const std::string &gcode, const std::string &key)
{
    const std::string tag = "; " + key + " = ";
    const size_t      p   = gcode.find(tag);
    if (p == std::string::npos)
        return {};
    const size_t e = gcode.find('\n', p);
    return gcode.substr(p + tag.size(), e == std::string::npos ? std::string::npos : e - p - tag.size());
}

class NonPlanar final : public Module
{
public:
    NonPlanar(const Settings &s, const std::string &gcode)
    {
        // One height field per object with curved layers: revo_nonplanar_field, then _1, _2, ...
        for (size_t i = 0;; ++i) {
            const std::string sfx  = i == 0 ? std::string() : "_" + std::to_string(i);
            const std::string path = header_value(gcode, "revo_nonplanar_field" + sfx);
            if (path.empty())
                break;
            std::ifstream in(path, std::ios::binary);
            if (!in) {
                m_error = "Non-planar layers: the height field is missing.";
                return;
            }
            auto f = Field::load(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
            if (!f) {
                m_error = "Non-planar layers: the height field cannot be read.";
                return;
            }
            m_fields.push_back(std::move(f));
            m_slope_flows.push_back(std::atof(header_value(gcode, "revo_nonplanar_slope_flow" + sfx).c_str()));
        }
        if (m_fields.empty())
            return;
        select(0);
        // Belt Sequential prints every piece at the same place after the belt has moved the previous one away.
        m_belt_sequential = gcode.find("FLAT_BELT_INFO MODE=sequential") != std::string::npos;
        m_relative_e = s.num("use_relative_e_distances") != 0.;
        // The thicker curved layers and the lifted top add flow the slicer's volumetric limit never saw:
        // pieces that would go over the filament's limit are slowed down instead.
        // The slicer writes each filament's limit for the nozzle variant in use (Standard / High Flow).
        for (size_t i = 0, n = std::max<size_t>(1, s.count("filament_max_volumetric_speed")); i < n; ++i) {
            const double d = s.num("filament_diameter", i, 1.75);
            m_max_flows.push_back(s.num("filament_max_volumetric_speed", i));
            m_filament_areas.push_back(0.25 * 3.141592653589793 * d * d);
        }
        set_tool(0);
        std::vector<V2> shape;
        std::istringstream sh(header_value(gcode, "revo_nonplanar_shape"));
        for (double r, z; sh >> r >> z;)
            shape.push_back({r, z});
        m_clearance = std::make_unique<Clearance>(shape);
    }
    const char *name() const override { return "nonplanar"; }
    bool        enabled() const override { return !m_fields.empty() || !m_error.empty(); }
    const std::string &error() const { return m_error; }
    std::string summary() const override
    {
        return std::to_string(m_collisions) + " collisions, " + std::to_string(m_lifted) + " travels lifted, " + std::to_string(m_smoothed) +
               " top moves smoothed, " + std::to_string(m_slowed) + " pieces slowed to the flow limit";
    }
    std::vector<std::pair<std::string, double>> values() const override
    {
        if (m_collisions == 0)
            return {};
        return {{"nonplanar_collisions", double(m_collisions)},
                {"nonplanar_first_z_x100", 100. * m_first_z},
                {"nonplanar_first_x_x10", 10. * m_first.x},
                {"nonplanar_first_y_x10", 10. * m_first.y}};
    }

    std::string process_layer(std::string gcode) override
    {
        if (m_fields.empty())
            return gcode;
        double print_z = m_layer_z;
        if (const size_t p = gcode.find("\n;Z:"); p != std::string::npos)
            print_z = std::atof(gcode.c_str() + p + 4);
        // Printing by object: a layer lower than the last one starts the next object from its flat base.
        if (print_z < m_last_print_z - kEps) {
            m_layer_z = 0.;
            if (m_belt_sequential && m_clearance)
                m_clearance->clear();
        }
        m_last_print_z = print_z;
        std::string out;
        out.reserve(gcode.size() + gcode.size() / 4);
        size_t begin = 0;
        while (begin <= gcode.size()) {
            size_t eol = gcode.find('\n', begin);
            if (eol == std::string::npos)
                eol = gcode.size();
            const std::string_view line(gcode.data() + begin, eol - begin);
            const bool             last = eol == gcode.size();
            begin                       = eol + 1;
            auto keep = [&]() {
                out.append(line.data(), line.size());
                out += '\n';
            };
            if (line.rfind(";REVO_NP_ORIGIN:", 0) == 0) {
                // ";REVO_NP_ORIGIN:x,y[,field]": the moves that follow belong to this object (field -1: not curved).
                const char *c = line.data() + 16;
                char       *e = nullptr;
                m_origin.x    = std::strtod(c, &e);
                int idx       = 0;
                if (e && *e == ',') {
                    m_origin.y = std::strtod(e + 1, &e);
                    if (e && *e == ',')
                        idx = std::atoi(e + 1);
                }
                select(idx);
                keep();
                if (last)
                    break;
                continue;
            }
            if (line.rfind(";TYPE:", 0) == 0) {
                const std::string_view t = line.substr(6);
                m_top_type = t == "Top surface" || t == "Ironing" ? (t == "Ironing" ? 2 : 1) : 0;
            }
            const GLine l = parse_line(line);
            if (l.cmd.size() > 1 && l.cmd[0] == 'T' && std::isdigit(static_cast<unsigned char>(l.cmd[1]))) {
                set_tool(size_t(std::atoi(std::string(l.cmd.substr(1)).c_str())));
                keep();
            } else if (l.cmd == "M82") { m_relative_e = false; keep(); }
            else if (l.cmd == "M83") { m_relative_e = true; keep(); }
            else if (l.cmd == "G92") {
                if (l.has_axis('E'))
                    m_e_in = m_e_out = l.val[int('E')];
                keep();
            } else if (l.cmd != "G0" && l.cmd != "G1" && l.cmd != "G2" && l.cmd != "G3")
                keep();
            else
                move(l, line, print_z, out);
            if (last)
                break;
        }
        if (!out.empty() && out.back() == '\n')
            out.pop_back();
        return out;
    }

private:
    std::vector<std::shared_ptr<Field>> m_fields;
    std::vector<double>        m_slope_flows;
    const Field               *m_field = nullptr; // field of the object being printed, null when it is not curved
    bool                       m_belt_sequential = false;
    double                     m_last_print_z = 0.;
    void select(int idx)
    {
        m_field      = idx >= 0 && size_t(idx) < m_fields.size() ? m_fields[size_t(idx)].get() : nullptr;
        m_slope_flow = m_field ? m_slope_flows[size_t(idx)] : 0.;
    }
    std::unique_ptr<Clearance> m_clearance;
    std::string                m_error;
    bool                       m_relative_e = true;
    double                     m_max_flow = 0., m_filament_area = 0., m_feed = 0.;
    std::vector<double>        m_max_flows, m_filament_areas;
    void set_tool(size_t t)
    {
        if (m_max_flows.empty())
            return;
        t                = std::min(t, m_max_flows.size() - 1);
        m_max_flow       = m_max_flows[t];
        m_filament_area  = m_filament_areas[t];
    }
    int                        m_slowed = 0;
    bool                       m_feed_slowed = false;
    double                     m_piece_z = 0.;
    double                     m_slope_flow = 0., m_z_cmd = 0., m_layer_z = 0., m_e_in = 0., m_e_out = 0., m_first_z = 0.;
    V2                         m_pos, m_origin, m_first;
    size_t                     m_collisions = 0, m_lifted = 0, m_smoothed = 0;
    int                        m_top_type = 0; // 1 top surface, 2 ironing

    // Where the curved layers could not follow the top, its last lines go up onto the real top (at most one layer):
    // the steps below stay under them. Returns the Z and the extrusion factor for the thicker line.
    std::pair<double, double> smooth_top(const Field &field, const V2 &pg, double z_nominal) const
    {
        if (m_top_type == 0 || !field.clamped(pg))
            return {z_nominal, 1.};
        // Share of the neighbourhood (1.5 and 3 mm around) that is lifted too: the lift fades out over
        // the last 3 mm instead of ending in a sharp edge, and lines with lifted neighbours on all sides
        // get more of the gap filled than lines at an edge or a hole, where extra flow made beads.
        int in = 0, n = 0;
        for (double r : {1.5, 3.})
            for (int i = 0; i < 8; ++i) {
                const double a = i * 0.7853981633974483;
                in += field.clamped(pg + V2(r * std::cos(a), r * std::sin(a))) ? 1 : 0;
                ++n;
            }
        const double w  = double(in) / n;
        const double t  = field.k(pg) * field.m_layer_height;
        const double dz = w * (std::clamp(field.surface_z(pg), z_nominal, z_nominal + t) - z_nominal);
        const double f  = m_top_type == 1 ? 1. + (0.2 + 0.4 * w * w) * dz / std::max(t, kEps) : 1.;
        return {z_nominal + dz, f};
    }

    static void num(std::string &o, char axis, double v, int digits)
    {
        char b[48];
        std::snprintf(b, sizeof(b), " %c%.*f", axis, digits, v);
        o += b;
    }

    void move(const GLine &l, std::string_view line, double print_z, std::string &out)
    {
        const bool   arc  = l.cmd == "G2" || l.cmd == "G3";
        const V2     from = m_pos;
        const V2     to(l.has_axis('X') ? l.val[int('X')] : m_pos.x, l.has_axis('Y') ? l.val[int('Y')] : m_pos.y);
        const double z_from = m_z_cmd;
        const double z_to   = l.has_axis('Z') ? l.val[int('Z')] : m_z_cmd;
        if (l.has_axis('Z') && m_layer_z < print_z - kEps && z_to > print_z - kEps)
            m_layer_z = print_z;
        double de = 0.;
        if (l.has_axis('E'))
            de = m_relative_e ? l.val[int('E')] : l.val[int('E')] - m_e_in;
        const bool e_synced = m_relative_e || m_e_out == m_e_in;
        if (l.has_axis('F'))
            m_feed = l.val[int('F')];
        m_pos   = to;
        m_z_cmd = z_to;
        if (l.has_axis('E') && !m_relative_e)
            m_e_in = l.val[int('E')];

        const bool curved = m_field && m_layer_z > m_field->z_base() + kEps;
        // Only the curved branches below read the field; a flat object borrows the first one.
        const Field &field = curved ? *m_field : *m_fields.front();
        const double length0 = (to - from).norm();
        const bool   pieced  = curved && (l.has_axis('X') || l.has_axis('Y')) && length0 >= kEps && !(l.cmd == "G2" || l.cmd == "G3");
        if (m_feed_slowed && !pieced) {
            // a slowed piece left a lower feed in effect: restore the commanded one before an unsplit move
            if (!l.has_axis('F')) {
                std::string f = "G1";
                num(f, 'F', m_feed, 0);
                out += f + '\n';
            }
            m_feed_slowed = false;
        }
        if (!curved && (e_synced || !l.has_axis('E'))) {
            if (l.has_axis('E'))
                m_e_out += de;
            out.append(line.data(), line.size());
            out += '\n';
            return;
        }
        std::string comment(l.comment);
        while (!comment.empty() && comment.front() == ' ')
            comment.erase(comment.begin());
        if (comment.size() > 120)
            comment.clear();
        auto emit_e = [&](std::string &o, double e) {
            m_e_out += e;
            num(o, 'E', m_relative_e ? e : m_e_out, 5);
        };
        auto curved_z = [&](const V2 &pg, double z_cmd) {
            return curved ? field.curve_z(pg - m_origin, m_layer_z) + (z_cmd - m_layer_z) : z_cmd;
        };
        auto finish = [&](std::string &o, bool with_comment) {
            if (with_comment && !comment.empty())
                o += " ; " + comment;
            out += o;
            out += '\n';
        };
        const std::string cmd(l.cmd);
        if (arc) {
            std::string o = cmd;
            if (l.has_axis('X')) num(o, 'X', to.x, 3);
            if (l.has_axis('Y')) num(o, 'Y', to.y, 3);
            if (l.has_axis('Z') || curved) num(o, 'Z', curved_z(to, z_to), 3);
            if (l.has_axis('I')) num(o, 'I', l.val[int('I')], 3);
            if (l.has_axis('J')) num(o, 'J', l.val[int('J')], 3);
            if (l.has_axis('R')) num(o, 'R', l.val[int('R')], 3);
            if (l.has_axis('E')) emit_e(o, de > 0. && curved ? de * field.flow_scale(0.5 * (from + to) - m_origin, m_layer_z) : de);
            if (l.has_axis('F')) num(o, 'F', l.val[int('F')], 0);
            finish(o, true);
            return;
        }
        const double length = (to - from).norm();
        const bool   moves  = l.has_axis('X') || l.has_axis('Y');
        if (!curved || !moves || length < kEps) {
            std::string o = cmd;
            if (l.has_axis('X')) num(o, 'X', to.x, 3);
            if (l.has_axis('Y')) num(o, 'Y', to.y, 3);
            if (l.has_axis('Z') || (curved && moves)) num(o, 'Z', curved_z(to, z_to), 3);
            if (l.has_axis('E')) emit_e(o, de > 0. && curved && moves ? de * field.flow_scale(to - m_origin, m_layer_z) : de);
            if (l.has_axis('F')) num(o, 'F', l.val[int('F')], 0);
            finish(o, true);
            return;
        }
        const int pieces = std::max(1, int(std::ceil(length)));
        for (int i = 1; i <= pieces; ++i) {
            const double t0 = double(i - 1) / pieces, t1 = double(i) / pieces;
            const V2     p  = from + (to - from) * t1;
            const double zc = z_from + (z_to - z_from) * t1;
            std::string  o  = cmd;
            num(o, 'X', p.x, 3);
            num(o, 'Y', p.y, 3);
            double     z_out    = curved_z(p, zc);
            const bool extrudes = l.has_axis('E') && de > 0.;
            double     top_flow = 1.;
            if (extrudes && curved) {
                const auto [zs, f] = smooth_top(field, p - m_origin, z_out);
                if (zs > z_out + kEps)
                    ++m_smoothed;
                z_out    = zs;
                top_flow = f;
            }
            if (!extrudes && curved && m_top_type != 0 && field.clamped(p - m_origin)) {
                const double over = field.surface_z(p - m_origin) + 0.4;
                if (z_out < over) {
                    z_out = over;
                    ++m_lifted;
                }
            }
            if (m_clearance && !m_clearance->empty()) {
                const double need = m_clearance->min_tip_z(p);
                // Travels clear the printed top by 0.4 mm, including the lines lifted onto it,
                // so the nozzle does not drag across the finished surface.
                if (!extrudes && z_out < need + 0.4) {
                    z_out = need + 0.4;
                    ++m_lifted;
                } else if (extrudes && z_out < need - 0.05) {
                    if (m_collisions++ == 0) {
                        m_first_z = m_layer_z;
                        m_first   = p;
                    }
                }
                if (extrudes)
                    m_clearance->printed(p, z_out);
            }
            num(o, 'Z', z_out, 3);
            if (l.has_axis('E')) {
                double e = de / pieces;
                if (e > 0.) {
                    e *= field.flow_scale(from + (to - from) * (0.5 * (t0 + t1)) - m_origin, m_layer_z) * top_flow;
                    if (m_slope_flow > 0.) {
                        const V2     q   = from + (to - from) * t0;
                        const double run = (p - q).norm();
                        const double dz  = curved_z(p, zc) - curved_z(q, z_from + (z_to - z_from) * t0);
                        if (run > kEps)
                            e *= 1. + m_slope_flow * (len2(run, dz) / run - 1.);
                    }
                }
                emit_e(o, e);
                // mm³/s of this piece at the commanded feed; above the limit the piece runs slower
                double f_out = m_feed;
                if (e > 0. && m_max_flow > 0. && m_feed > 0.) {
                    const double run  = len2((p - (from + (to - from) * t0)).norm(), z_out - m_piece_z);
                    const double secs = run / (m_feed / 60.);
                    const double flow = secs > kEps ? e * m_filament_area / secs : 0.;
                    if (flow > m_max_flow) {
                        f_out = std::floor(m_feed * m_max_flow / flow);
                        ++m_slowed;
                    }
                }
                if (f_out < m_feed - 0.5 || m_feed_slowed) {
                    num(o, 'F', f_out, 0);
                    m_feed_slowed = f_out < m_feed - 0.5;
                } else if (i == 1 && l.has_axis('F'))
                    num(o, 'F', l.val[int('F')], 0);
            } else if (i == 1 && l.has_axis('F'))
                num(o, 'F', l.val[int('F')], 0);
            else if (m_feed_slowed && m_feed > 0.) {
                num(o, 'F', m_feed, 0);
                m_feed_slowed = false;
            }
            m_piece_z = z_out;
            finish(o, i == pieces);
        }
    }
};

} // namespace

std::unique_ptr<Module> make_nonplanar(const Settings &s, const std::string &gcode, std::string &error)
{
    auto m = std::make_unique<NonPlanar>(s, gcode);
    error  = m->error();
    return m;
}

} // namespace revo
