// [r]evo engine – strength: bonding between layers from a thermal model of the print.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// The bed is a grid of 2 mm cells. Each cell remembers when it was last printed. When the nozzle lays a line over a
// cell, the line below has cooled for the time since then:
//     T_below = ambient + (T_nozzle - ambient) * exp(-elapsed / tau)
// Below glass + 15 °C the layers fuse poorly (a cold interface); far above it the layer below is still soft (a hot
// interface: sagging, lost detail). Per layer, by printed length:
//   - mostly cold: the part cooling fan runs slower, at most by 30 % and never below the filament's minimum, so the
//     layer below keeps its heat; overhangs and bridges keep their fan;
//   - partly hot: the layer prints slower, until its hot cells have had time to cool, at most down to half speed.
// The first layer is left alone. The log and the slicer get the number of corrected layers and the weakest height.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_map>

#include "../module.hpp"

namespace revo {
namespace {

constexpr double cell        = 2.;
constexpr double max_fan_cut = 0.3, min_speed = 0.5;
// Share of the gap to the nozzle temperature a printed cell gives to each neighbour: thick walls and solid areas
// keep their heat longer than single lines.
constexpr double spread = 0.1;
// How far above the bed its heat reaches (e-folding height, mm), and how much a fan at full speed shortens cooling.
constexpr double bed_reach = 3., fan_gain = 2.;
constexpr long long row = 1000003LL;

struct Cell
{
    double temp, time; // temperature when last heated, and when
};

// Replaces or appends parameter `c` of a G-code line, keeping a comment.
std::string with_param(const std::string &raw, char c, double v, int decimals)
{
    const size_t semi = raw.find(';');
    std::string  code = raw.substr(0, semi), rest = semi == std::string::npos ? "" : raw.substr(semi);
    char         num[32];
    std::snprintf(num, sizeof(num), "%.*f", decimals, v);
    size_t p = 0;
    while ((p = code.find(c, p)) != std::string::npos) {
        if (p > 0 && code[p - 1] == ' ') {
            size_t q = p + 1;
            while (q < code.size() && code[q] != ' ')
                ++q;
            return code.substr(0, p + 1) + num + code.substr(q) + rest;
        }
        ++p;
    }
    while (!code.empty() && code.back() == ' ')
        code.pop_back();
    return code + " " + c + num + (rest.empty() ? "" : " " + rest);
}

class Strength : public Module
{
public:
    explicit Strength(const Settings &s)
    {
        m_fix     = s.num("interlayer_strength", 0, 0.) != 0.;
        m_on      = true; // the map for the preview is always drawn; corrections only when asked for
        m_glass   = s.num("temperature_vitrification", 0, 0.);
        m_ambient = std::max(25., s.num("chamber_temperature", 0, 25.));
        m_nozzle  = s.num("nozzle_temperature", 0, 210.);
        // Calibrated per filament (Calibration → Layer bonding); without a calibration, the built-in estimates.
        const double cal = s.num("interlayer_cooling_time", 0, 0.);
        m_tau     = std::max(1., cal > 0. ? cal : s.num("adaptive_nozzle_temperature_cooling_time", 0, 20.));
        m_cold    = std::max(0., s.num("interlayer_bond_min", 0, 15.));
        m_hot     = std::max(m_cold + 5., s.num("interlayer_bond_max", 0, 70.));
        m_min_fan = std::clamp(s.num("fan_min_speed", 0, 0.), 0., 100.) * 2.55;
        // A cold layer also gets a slightly hotter nozzle, within the filament's range.
        m_bump    = std::clamp(s.num("nozzle_temperature_range_high", 0, m_nozzle) - m_nozzle, 0., 5.);
        m_pos.relative_e = s.num("use_relative_e_distances") != 0.;
        // The bed for the plate in use.
        const std::string plate = s.str("curr_bed_type");
        const char *key = plate.find("Textured Cool") != std::string::npos ? "textured_cool_plate_temp" :
                          plate.find("Supertack") != std::string::npos     ? "supertack_plate_temp" :
                          plate.find("Cool") != std::string::npos          ? "cool_plate_temp" :
                          plate.find("Engineering") != std::string::npos ? "eng_plate_temp" :
                          plate.find("Textured") != std::string::npos    ? "textured_plate_temp" :
                                                                           "hot_plate_temp";
        m_bed = std::max(m_ambient, s.num(key, 0, m_ambient));
        if (m_glass <= 0. || m_nozzle <= m_glass + m_cold)
            m_on = m_fix = false;
    }
    const char *name() const override { return "strength"; }
    bool        enabled() const override { return m_on; }

    std::string process_layer(std::string gcode) override
    {
        std::vector<std::string> lines;
        for (size_t p = 0; p <= gcode.size();) {
            size_t q = gcode.find('\n', p);
            if (q == std::string::npos)
                q = gcode.size();
            lines.push_back(gcode.substr(p, q - p));
            p = q + 1;
        }
        if (!lines.empty() && lines.back().empty() && !gcode.empty() && gcode.back() == '\n')
            lines.pop_back();

        // Pass 1: the interfaces this layer makes, and the time it takes.
        const double t_cold = m_glass + m_cold, t_hot = m_glass + m_hot;
        double       len = 0., cold = 0., hot = 0., layer_time = 0., hot_need = 0.;
        Position     pos = m_pos;
        double       t   = m_time;
        // Cells heated on this layer, applied to the grid once the layer's timing is final.
        std::unordered_map<long long, Cell> layer_cells;
        const double tau = m_tau / (1. + fan_gain * std::clamp(m_fan / 255., 0., 1.));
        auto ambient_at  = [&](double z) { return m_ambient + (m_bed - m_ambient) * std::exp(-z / bed_reach); };
        auto find_cell   = [&](long long key) -> const Cell * {
            if (auto it = layer_cells.find(key); it != layer_cells.end())
                return &it->second;
            if (auto it = m_cells.find(key); it != m_cells.end())
                return &it->second;
            return nullptr;
        };
        std::vector<float> line_temp(lines.size(), 0.f); // the layer below under each line, for the preview
        for (size_t li = 0; li < lines.size(); ++li) {
            const std::string &raw = lines[li];
            const Line l = Line::parse(raw);
            if (l.cmd == "G1" || l.cmd == "G0") {
                const double dx = pos.dx(l), dy = pos.dy(l), de = pos.de(l);
                const double f  = l.has('F') ? l.get('F') : pos.f;
                const double d  = len2(dx, dy);
                const double dt = f > 0. ? d / (f / 60.) : 0.;
                if (de > 0. && d > 0.) {
                    const int n = std::max(1, int(d / cell));
                    double    sum_t = 0.;
                    int       known = 0;
                    for (int k = 0; k < n; ++k) {
                        const double fx = pos.x + dx * (k + 0.5) / n, fy = pos.y + dy * (k + 0.5) / n;
                        const long long key = (long long) std::floor(fx / cell) * row + (long long) std::floor(fy / cell);
                        const double now = t + dt * (k + 0.5) / n;
                        const double amb = ambient_at(pos.z);
                        auto temp_of = [&](const Cell &c) { return amb + (c.temp - amb) * std::exp(-(now - c.time) / tau); };
                        // The layer below: the grid as the previous layers left it (lines of this layer share cells).
                        const auto   bit   = m_cells.find(key);
                        const Cell  *below = bit == m_cells.end() ? nullptr : &bit->second;
                        if (below != nullptr && m_layer > 0) {
                            const double tb = temp_of(*below);
                            sum_t += tb, ++known;
                            const double w  = d / n;
                            len += w;
                            if (tb < t_cold)
                                cold += w;
                            else if (tb > t_hot) {
                                hot += w;
                                // Time this cell still needs to fall to the hot limit.
                                if (t_hot > amb)
                                    hot_need = std::max(hot_need, tau * std::log((tb - amb) / (t_hot - amb)));
                            }
                        }
                        // The new line is at nozzle temperature; its neighbours take some of its heat.
                        for (long long nk : {key - row - 1, key - row, key - row + 1, key - 1, key + 1, key + row - 1, key + row, key + row + 1})
                            if (const Cell *c = find_cell(nk)) {
                                const double tn = temp_of(*c);
                                layer_cells[nk] = {tn + spread * (m_nozzle - tn), now};
                            }
                        layer_cells[key] = {m_nozzle, now};
                    }
                    if (known > 0)
                        line_temp[li] = float(sum_t / known);
                }
                t += dt;
                layer_time += dt;
            }
            pos.apply(l);
        }

        // Pass 2: the correction.
        double speed = 1., fan = 1.;
        bool   changed = false;
        if (m_fix && len > 0. && m_layer > 0) {
            if (hot > 0.2 * len && layer_time > 0.)
                speed = std::max(min_speed, layer_time / (layer_time + hot_need));
            else if (cold > 0.5 * len)
                fan = 1. - max_fan_cut * std::min(1., (cold / len - 0.5) / 0.5 + 0.5);
        }

        std::string out;
        out.reserve(gcode.size() + 64);
        // The fan is usually set once for many layers: lower it at the start of the layer, give it back at the end.
        const double fan_in = m_fan;
        if (fan < 1. && fan_in > 0.) {
            const double v = std::round(std::max(std::min(fan_in, m_min_fan), fan_in * fan));
            if (v < fan_in) {
                char buf[48];
                std::snprintf(buf, sizeof(buf), "M106 S%.0f ; revo: bonding\n", v);
                out += buf;
                changed = true;
            }
        }
        std::string type;
        Position    p2      = m_pos;
        for (size_t li = 0; li < lines.size(); ++li) {
            const std::string &raw  = lines[li];
            std::string        line = raw;
            // The preview colours lines by this, in steps of 2 °C.
            if (line_temp[li] > 0.f) {
                const int t2 = 2 * int(std::lround(line_temp[li] / 2.f));
                if (t2 != m_tag) {
                    out += ";REVO_BOND:" + std::to_string(t2) + "\n";
                    m_tag = t2;
                }
            }
            if (raw.rfind(";TYPE:", 0) == 0)
                type = raw.substr(6);
            const Line l = Line::parse(raw);
            if (l.cmd == "M106" && !l.has('P'))
                m_fan = l.get('S', 255.);
            else if (l.cmd == "M107")
                m_fan = 0.;
            if (fan < 1. && l.cmd == "M106" && l.has('S') && !l.has('P') && type.find("verhang") == std::string::npos &&
                type.find("ridge") == std::string::npos) {
                const double s = l.get('S');
                const double v = std::round(std::max(std::min(s, m_min_fan), s * fan));
                if (s > 0. && v < s)
                    line = with_param(raw, 'S', v, 0), changed = true;
            } else if (speed < 1. && (l.cmd == "G1") && l.has('F') && p2.de(l) > 0.) {
                line = with_param(raw, 'F', l.get('F') * speed, 0);
            } else if (speed < 1. && l.cmd == "G1" && l.has('F') && !l.has('X') && !l.has('Y') && !l.has('E') && !l.has('Z')) {
                // A bare feed rate before extrusions (the slicer sets F on its own line).
                line = with_param(raw, 'F', l.get('F') * speed, 0);
            }
            if (speed < 1. && line != raw)
                changed = true;
            p2.apply(l);
            out += line;
            out += '\n';
        }
        if (changed && fan < 1. && m_fan > 0.) {
            char buf[48];
            std::snprintf(buf, sizeof(buf), "M106 S%.0f ; revo: fan back\n", m_fan);
            out += buf;
        }
        if (fan < 1. && m_bump >= 1.) {
            // Hotter nozzle for the cold layer: the melt carries more heat into the layer below.
            char buf[64];
            std::snprintf(buf, sizeof(buf), "M104 S%.0f ; revo: bonding\n", m_nozzle + m_bump);
            out.insert(0, buf);
            std::snprintf(buf, sizeof(buf), "M104 S%.0f ; revo: nozzle back\n", m_nozzle);
            out += buf;
            changed = true;
        }
        if (!gcode.empty() && gcode.back() != '\n' && !out.empty())
            out.pop_back();

        // A cold layer the fan could not help (already at its minimum) stays a weak spot.
        if (!changed && len > 0. && m_layer > 0 && cold / len > m_weakest) {
            m_weakest   = cold / len;
            m_weakest_z = pos.z;
        }
        if (changed)
            ++(speed < 1. ? m_slowed : m_warmed);
        else
            speed = 1.;
        // The real times, after the correction, go into the grid.
        for (auto &[key, c] : layer_cells)
            m_cells[key] = {c.temp, m_time + (c.time - m_time) / speed};
        m_time += layer_time / speed;
        m_pos = pos;
        ++m_layer;
        return out;
    }

    std::vector<std::pair<std::string, double>> values() const override
    {
        return {{"strength_slowed_layers", double(m_slowed)},
                {"strength_warmed_layers", double(m_warmed)},
                {"strength_weakest_z", m_weakest > 0.5 ? m_weakest_z : 0.}};
    }
    std::string summary() const override
    {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "%zu layers slowed for cooling, %zu with less fan for bonding", m_slowed, m_warmed);
        return buf;
    }

private:
    bool     m_on = false, m_fix = false;
    double   m_glass = 0., m_ambient = 25., m_nozzle = 210., m_tau = 20., m_min_fan = 0.;
    Position m_pos;
    double   m_time = 0., m_fan = 0.;
    int      m_tag = -1000;
    size_t   m_layer = 0, m_slowed = 0, m_warmed = 0;
    double   m_weakest = 0., m_weakest_z = 0.;
    std::unordered_map<long long, Cell> m_cells;
    double m_bed = 25., m_bump = 0., m_cold = 15., m_hot = 70.;
};

} // namespace

std::unique_ptr<Module> make_strength(const Settings &s) { return std::make_unique<Strength>(s); }

} // namespace revo
