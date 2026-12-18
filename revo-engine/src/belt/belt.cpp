// [r]evo engine – Belt printing: replays the G-code of a long part segment by segment, or of a plate copy after copy.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// The slicer cuts the part's layers along the segment boundaries and writes the whole part once between
// ; REVO_BELT_START and ; REVO_BELT_END, with the plan it cut by. Here each segment's paths are taken from it, shifted
// back onto the bed by the belt advances so far, with the advance G-code between segments.
#include "belt.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <map>
#include <sstream>
#include <unordered_map>
#include <stdexcept>
#include <vector>

namespace revo {
namespace belt {

static constexpr double TRAVEL_HOP = 0.4;

namespace {

struct Move
{
    double x0, y0, x1, y1; // XY before and after
    double z0, z1;         // Z before and after: differs from the layer's Z on non-planar (curved) layers
    double e;              // relative E
    double f;              // feed rate in effect, mm/min
    bool   xy;             // moves in XY
};

struct Item
{
    bool        is_move = false;
    Move        move{};
    std::string raw;
};

struct Layer
{
    double            z = 0.;
    std::vector<Item> items;
    double            y_min = std::numeric_limits<double>::max(); // of the extrusions
    double            y_max = std::numeric_limits<double>::lowest();
};

bool read_param(const std::string &line, char key, double &out)
{
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == ';') break;
        if (line[i] == key && (i == 0 || line[i - 1] == ' ')) {
            out = std::atof(line.c_str() + i + 1);
            return true;
        }
    }
    return false;
}

// Part of the segment a-b with y in [lo, hi], as parameters t0 < t1 along it.
bool clip_y(double ya, double yb, double lo, double hi, double &t0, double &t1)
{
    t0 = 0.; t1 = 1.;
    const double dy = yb - ya;
    if (std::abs(dy) < 1e-9)
        return ya >= lo && ya <= hi;
    double ta = (lo - ya) / dy, tb = (hi - ya) / dy;
    if (ta > tb) std::swap(ta, tb);
    t0 = std::max(0., ta);
    t1 = std::min(1., tb);
    return t1 - t0 > 1e-9;
}

// V-steps: how far the boundary reaches back (towards -Y) at x on a layer, 0 at the tooth tips and the
// tooth depth in the valleys; a triangle wave along X, shifted by tooth_shift of a tooth per layer.
double tooth_offset(const LongPartsPlan &plan, double x, size_t layer_idx)
{
    double phase = (x - plan.x_origin) / plan.tooth_width + double(layer_idx) * plan.tooth_shift;
    phase -= std::floor(phase);
    return plan.tooth_depth * (1. - std::abs(2. * phase - 1.));
}

// Parts of the move a-b inside the band lo - offset(x) <= y <= hi - offset(x), as parameter
// intervals along it. The offset is linear between the tooth tips and valleys, so the move is cut
// there and each piece clipped against two straight lines.
std::vector<std::pair<double, double>> clip_teeth(const LongPartsPlan &plan, size_t layer_idx, double xa, double ya,
                                                  double xb, double yb, bool has_lo, double lo, bool has_hi, double hi)
{
    std::vector<double> cuts{0., 1.};
    const double dx = xb - xa;
    if (std::abs(dx) > 1e-9) {
        // phase(x) = x / W + s crosses a multiple of 1/2 at x = (n / 2 - s) * W
        const double s  = double(layer_idx) * plan.tooth_shift;
        const double x0 = plan.x_origin;
        const double p0 = 2. * ((std::min(xa, xb) - x0) / plan.tooth_width + s), p1 = 2. * ((std::max(xa, xb) - x0) / plan.tooth_width + s);
        for (double n = std::ceil(p0); n <= p1; n += 1.) {
            const double t = (x0 + (n / 2. - s) * plan.tooth_width - xa) / dx;
            if (t > 0. && t < 1.) cuts.push_back(t);
        }
        std::sort(cuts.begin(), cuts.end());
    }
    std::vector<std::pair<double, double>> out;
    for (size_t i = 0; i + 1 < cuts.size(); ++i) {
        const double a = cuts[i], b = cuts[i + 1];
        if (b - a < 1e-12) continue;
        // g(t) = y(t) + offset(x(t)) is linear on [a, b]; keep lo <= g <= hi
        auto g = [&](double t) { return ya + t * (yb - ya) + tooth_offset(plan, xa + t * dx, layer_idx); };
        const double ga = g(a), gb = g(b);
        double t0 = a, t1 = b;
        auto limit = [&](double bound, bool keep_above) {
            if (std::abs(gb - ga) < 1e-12) {
                if (keep_above ? ga < bound : ga > bound) t1 = t0 - 1.; // nothing on this piece
                return;
            }
            const double t = a + (bound - ga) / (gb - ga) * (b - a);
            if ((gb > ga) == keep_above) t0 = std::max(t0, t); // g rises: the kept part starts at t
            else                         t1 = std::min(t1, t);
        };
        if (has_lo) limit(lo, true);
        if (has_hi) limit(hi, false);
        if (t1 - t0 > 1e-9) {
            if (!out.empty() && std::abs(out.back().second - t0) < 1e-9) out.back().second = t1;
            else out.emplace_back(t0, t1);
        }
    }
    return out;
}


class Emitter
{
public:
    Emitter(std::ostringstream &out, double retract, double retract_f, double travel_f)
        : m_out(out), m_retract(retract), m_retract_f(retract_f), m_travel_f(travel_f) {}

    void set_shift(double dy) { m_dy = dy; }
    void set_x_shift(double dx) { m_dx = dx; }
    void set_layer_z(double z) { m_z = z; }
    void approach_from_above(double z) { m_high = true; m_cur_z = z; m_has_pos = false; }
    // The extruder is already retracted (a repeated block that starts where the previous one ended).
    void assume_retracted() { m_retracted = true; }
    // Travels on the same layer up to this long go straight, without a retract or a hop (Endless cloth: the
    // lines of the mesh are cut into short pieces, and a retract with a hop between each two stalled the print).
    void set_free_travel(double d) { m_free_travel = d; }

    // za, zb: the line's own Z on curved (non-planar) layers; at or below the layer's Z the line is flat.
    void extrude(double xa, double ya, double xb, double yb, double e, double f, double za = 0., double zb = 0.)
    {
        const bool curved = std::abs(za - m_z) > 1e-6 || std::abs(zb - m_z) > 1e-6;
        if (!curved)
            za = zb = m_z;
        if (!m_has_pos || len2(xa - m_x, ya - m_y) > 1e-3 || std::abs(m_cur_z - za) > 1e-6)
            travel(xa, ya, za);
        if (m_retracted) {
            m_out << "G1 E" << fmt(m_retract) << " F" << fmt(m_retract_f) << "\n";
            m_retracted = false;
        }
        m_out << "G1 X" << fmt(xb + m_dx) << " Y" << fmt(yb + m_dy);
        if (std::abs(zb - m_cur_z) > 1e-6)
            m_out << " Z" << fmt(zb);
        m_out << " E" << fmt5(e) << " F" << fmt(f) << "\n";
        mark_printed(xa, ya, za, xb, yb, zb);
        m_x = xb; m_y = yb; m_cur_z = zb;
    }

    void retract()
    {
        if (!m_retracted) {
            m_out << "G1 E-" << fmt(m_retract) << " F" << fmt(m_retract_f) << "\n";
            m_retracted = true;
        }
    }

    void lift_to(double z)
    {
        retract();
        m_out << "G1 Z" << fmt(z) << " F600\n";
        m_cur_z = z;
    }

private:
    void travel(double x, double y, double z)
    {
        // Curved (non-planar) layers: the straight path may cross a hump printed higher than both ends,
        // so the hop clears the highest printed top under the path, not just the start and end.
        const double over = m_has_pos ? highest_under(m_x, m_y, x, y) + TRAVEL_HOP : -1e30;
        if (!m_high && m_has_pos && std::abs(m_cur_z - z) < 1e-6 && len2(x - m_x, y - m_y) <= m_free_travel &&
            over - TRAVEL_HOP < z - 0.05) {
            m_out << "G0 X" << fmt(x + m_dx) << " Y" << fmt(y + m_dy) << " F" << fmt(m_travel_f) << "\n";
            m_x = x; m_y = y;
            return;
        }
        retract();
        if (m_high) {
            // After a belt advance: over the new start point first, only then down.
            m_out << "G0 X" << fmt(x + m_dx) << " Y" << fmt(y + m_dy) << " F" << fmt(m_travel_f) << "\n";
            m_out << "G1 Z" << fmt(z) << " F600\n";
            m_high = false;
        } else {
            m_out << "G1 Z" << fmt(std::max(std::max(m_cur_z, z) + TRAVEL_HOP, over)) << " F600\n";
            m_out << "G0 X" << fmt(x + m_dx) << " Y" << fmt(y + m_dy) << " F" << fmt(m_travel_f) << "\n";
            m_out << "G1 Z" << fmt(z) << " F600\n";
        }
        m_cur_z = z;
        m_x = x; m_y = y; m_has_pos = true;
    }

    // Printed tops in the part's own frame (before the belt shift), 1 mm cells: the part moves with the
    // belt, so its tops stay where they are in this frame for every later segment.
    static long long cell_key(int i, int j) { return (static_cast<long long>(i) << 32) ^ static_cast<unsigned int>(j); }
    void mark_printed(double xa, double ya, double za, double xb, double yb, double zb)
    {
        const int n = std::max(1, int(std::ceil(len2(xb - xa, yb - ya) / 0.5)));
        for (int k = 0; k <= n; ++k) {
            const double t = double(k) / n;
            const long long key = cell_key(int(std::lround(xa + (xb - xa) * t)), int(std::lround(ya + (yb - ya) * t)));
            auto [it, fresh] = m_tops.try_emplace(key, za + (zb - za) * t);
            if (!fresh)
                it->second = std::max(it->second, za + (zb - za) * t);
        }
    }
    // Highest printed top within a nozzle's reach (1 mm) of the straight path between two points.
    double highest_under(double xa, double ya, double xb, double yb) const
    {
        double top = -1e30;
        if (m_tops.empty())
            return top;
        const int n = std::max(1, int(std::ceil(len2(xb - xa, yb - ya) / 0.5)));
        for (int k = 0; k <= n; ++k) {
            const double t = double(k) / n;
            const int ci = int(std::lround(xa + (xb - xa) * t)), cj = int(std::lround(ya + (yb - ya) * t));
            for (int di = -1; di <= 1; ++di)
                for (int dj = -1; dj <= 1; ++dj) {
                    auto it = m_tops.find(cell_key(ci + di, cj + dj));
                    if (it != m_tops.end())
                        top = std::max(top, it->second);
                }
        }
        return top;
    }

    static std::string fmt(double v) { char b[32]; std::snprintf(b, sizeof(b), "%.3f", v); return b; }
    static std::string fmt5(double v) { char b[32]; std::snprintf(b, sizeof(b), "%.5f", v); return b; }

    std::ostringstream &m_out;
    double m_retract, m_retract_f, m_travel_f;
    double m_dx = 0., m_dy = 0., m_z = 0., m_cur_z = 0., m_x = 0., m_y = 0., m_free_travel = 0.;
    bool   m_has_pos = false, m_retracted = false, m_high = false;
    std::unordered_map<long long, double> m_tops;
};

} // namespace

size_t long_parts_segments(const LongPartsPlan &plan, double length)
{
    size_t n_seg = 1;
    while (double(n_seg) * plan.advance + plan.seam < length)
        ++n_seg;
    return n_seg;
}

double long_parts_boundary(const LongPartsPlan &plan, double y_front, size_t j, size_t layer_idx, double z)
{
    const double recede = !plan.steps ? z / plan.tan_alpha :
        plan.step_height > 0. ? std::floor(z / plan.step_height - 1e-6) * plan.step : double(layer_idx) * plan.step;
    return y_front + double(j) * plan.advance + plan.seam - recede;
}

// Purge before the first layer: two wide lines along the part's front edge, touching it, so the nozzle primes
// on the bed instead of leaving a blob in the print, and the purge stays stuck to the part (it goes off the
// belt with it, nothing loose for the next segment). The lines run across the width the first layer covers
// within PURGE_EDGE of the front edge.
static void purge_front(Emitter &em, const Layer &layer, double y_front)
{
    constexpr double PURGE_EDGE = 3., WIDTH = 1.0, FILAMENT_AREA = 2.405, MIN_LEN = 10., F = 900.;
    double xa = std::numeric_limits<double>::max(), xb = std::numeric_limits<double>::lowest();
    for (const Item &it : layer.items)
        if (it.is_move && it.move.e > 0.)
            for (const auto &[x, y] : {std::pair{it.move.x0, it.move.y0}, std::pair{it.move.x1, it.move.y1}})
                if (y <= y_front + PURGE_EDGE) { xa = std::min(xa, x); xb = std::max(xb, x); }
    // the first layer's height from its own extrusions (the layer's Z may not be known before its first move)
    double h = 0.;
    for (const Item &it : layer.items)
        if (it.is_move && it.move.e > 0.) { h = it.move.z1; break; }
    if (xb - xa < MIN_LEN || h < 0.05 || h > 1.)
        return;
    em.set_layer_z(h);
    const double e = WIDTH * h / FILAMENT_AREA; // per mm
    const double y1 = y_front - WIDTH * 0.5 + 0.2, y2 = y1 - WIDTH * 0.9;
    em.extrude(xb, y1, xa, y1, e * (xb - xa), F, h, h);
    em.extrude(xa, y1, xa, y2, e * (y1 - y2), F, h, h);
    em.extrude(xa, y2, xb, y2, e * (xb - xa), F, h, h);
}

static bool parse_layers(const std::string &layers_gcode, std::vector<Layer> &layers, double &y_front, double &y_back)
{
    layers.assign(1, Layer{}); // layers[0]: whatever comes before the first layer change
    double x = 0., y = 0., z = 0., f = 1800.;
    {
        std::istringstream in(layers_gcode);
        std::string line;
        while (std::getline(in, line)) {
            if (line.rfind(";LAYER_CHANGE", 0) == 0)
                layers.emplace_back();
            Layer &layer = layers.back();
            const bool g0 = line.rfind("G0 ", 0) == 0, g1 = line.rfind("G1 ", 0) == 0;
            if (line.rfind("G2 ", 0) == 0 || line.rfind("G3 ", 0) == 0)
                throw std::runtime_error("Belt printing needs Arc fitting disabled.");
            if (line.rfind(";Z:", 0) == 0 && layers.size() > 1)
                layer.z = std::atof(line.c_str() + 3);
            if (!g0 && !g1) {
                Item it; it.raw = line;
                layer.items.push_back(std::move(it));
                continue;
            }
            Move m{x, y, x, y, z, z, 0., f, false};
            double v;
            if (read_param(line, 'F', v)) f = m.f = v;
            if (read_param(line, 'X', v)) m.x1 = v;
            if (read_param(line, 'Y', v)) m.y1 = v;
            if (read_param(line, 'E', v)) m.e = v;
            if (read_param(line, 'Z', v)) {
                if (layer.z == 0. && layers.size() > 1) layer.z = v;
                z = m.z1 = v;
            }
            m.xy = len2(m.x1 - m.x0, m.y1 - m.y0) > 1e-9;
            x = m.x1; y = m.y1;
            if (m.xy && m.e > 0.) {
                layer.y_min = std::min({layer.y_min, m.y0, m.y1});
                layer.y_max = std::max({layer.y_max, m.y0, m.y1});
                Item it; it.is_move = true; it.move = m;
                layer.items.push_back(std::move(it));
            }
            // Travels, retracts, wipes and Z hops are left out: the emitter makes its own.
        }
    }
    // A layer's height: the Z the layer change moved to (the first Z found in it).
    y_front = std::numeric_limits<double>::max();
    y_back  = std::numeric_limits<double>::lowest();
    for (size_t i = 1; i < layers.size(); ++i) {
        y_front = std::min(y_front, layers[i].y_min);
        y_back  = std::max(y_back, layers[i].y_max);
        if (layers[i].z == 0.)
            layers[i].z = layers[i - 1].z;
    }
    return layers.size() >= 2 && y_front <= y_back;
}

std::string segment_long_parts(const std::string   &layers_gcode,
                               const LongPartsPlan &plan,
                               const Settings      &config,
                               double               part_height,
                               const Part          &part,
                               const std::string   &advance_gcode)
{
    // 1) Parse into layers, with every move's start and end point.
    std::vector<Layer> layers;
    double y_front, y_back;
    if (!parse_layers(layers_gcode, layers, y_front, y_back))
        return layers_gcode;

    // 2) Segment boundaries along the part: Ys_j = j * advance + seam, receding with each layer. They are
    //    measured from the part's outline, the same as the cuts in its layers (cut_long_parts_layers), so
    //    every path lies inside one segment.
    if (part.defined) {
        y_front = part.y_min;
        y_back  = part.y_max;
    }
    const double length = y_back - y_front;
    const size_t n_seg  = long_parts_segments(plan, length);
    auto boundary = [&](size_t j, size_t layer_idx /* 0 based */) {
        return long_parts_boundary(plan, y_front, j, layer_idx, layers[layer_idx + 1].z);
    };

    const double retract   = config.num("retraction_length", 0, 0.8);
    const double retract_f = 60. * config.num("retraction_speed", 0, 30.);
    const double travel_v  = config.num("travel_speed", 0, 150.);
    const double travel_f  = 60. * (std::isfinite(travel_v) && travel_v > 0. ? travel_v : 150.);

    const bool endless = (config.num("flat_belt_endless") != 0.) || plan.cloth;
    if (endless && n_seg < 3)
        throw std::runtime_error("Endless printing repeats a middle segment of the part, so the model must be at least " +
                                 std::to_string(std::lround(2. * plan.advance + plan.seam + 1.)) + " mm long.");

    std::ostringstream out;
    Emitter em(out, retract, retract_f, travel_f);
    em.set_x_shift(plan.x_shift);
    // Endless cloth: hops between the pieces of the mesh lines stay over the cloth, up to two infill cells
    if (plan.cloth)
        em.set_free_travel(2. * std::max(plan.cell, 5.));
    for (const Item &it : layers.front().items)
        if (!it.is_move)
            out << it.raw << "\n";
    // Revo OS (FLAT_BELT_INFO in revo.cfg): the screen counts segments instead of a file percentage, and
    // shows the belt length printed for Endless (START: the part's length on the belt after the first segment).
    {
        const int target = endless ? (int(config.num("flat_belt_endless_count")) > 0 ? 1 + int(config.num("flat_belt_endless_count")) : 0) : int(n_seg);
        char info[256];
        std::snprintf(info, sizeof(info),
                      "FLAT_BELT_INFO MODE=%s TARGET=%d LOOP=%d FILE_UNITS=%d ADVANCE=%.3f START=%.1f UNIT=segment ENDLESS=%d SEGMENTS=%d%s\n",
                      endless ? "endless" : "long", target, endless ? 1 : 0, endless ? 2 : int(n_seg), plan.advance,
                      plan.advance + plan.seam, endless ? 1 : 0, endless ? 0 : int(n_seg),
                      // Endless cloth counts like Endless; CLOTH=1 only names it on the printer
                      plan.cloth ? " CLOTH=1" : "");
        out << info;
    }

    // paths the replay had to cut at a boundary; the layers are cut along the seam while slicing, so none should
    size_t clipped = 0;
    bool   purged  = false;
    auto emit_segment = [&](size_t k) {
        // Segment k sits on the bed after k advances, in the print zone at the back of the bed.
        em.set_shift(plan.bed_y_min - y_front - double(k) * plan.advance);
        for (size_t li = 1; li < layers.size(); ++li) {
            const Layer &layer = layers[li];
            const bool   has_lo = k > 0, has_hi = k + 1 < n_seg;
            // Endless cloth or Long parts without seam walls: the layers are not cut, so this segment's lines run on into the previous one to weld the seam
            // The first segment starts at the front edge of the print zone: anything printed in front of the part
            // (the brim's front strip) would lie outside the bed, so it is left out.
            const double lo = has_lo ? boundary(k, li - 1) - plan.overlap : y_front;
            const double hi = has_hi ? boundary(k + 1, li - 1) : std::numeric_limits<double>::max();
            // V-steps: the boundary reaches back by up to one tooth depth from these
            const double reach = plan.vsteps ? plan.tooth_depth : 0.;
            if (layer.y_max < lo - reach || layer.y_min > hi)
                continue;
            em.set_layer_z(layer.z);
            if (k == 0 && li == 1 && !purged) {
                purged = true;
                purge_front(em, layer, y_front);
            }
            for (const Item &it : layer.items) {
                if (!it.is_move) {
                    out << it.raw << "\n";
                    continue;
                }
                Move m = it.move;
                if (!has_lo) { // in front of the part's front edge: outside the bed
                    double a, b;
                    if (!clip_y(m.y0, m.y1, lo, std::numeric_limits<double>::max(), a, b))
                        continue;
                    if (b - a < 1. - 1e-6) ++clipped;
                    const double x0 = m.x0 + a * (m.x1 - m.x0), y0 = m.y0 + a * (m.y1 - m.y0), z0 = m.z0 + a * (m.z1 - m.z0);
                    m.x1 = m.x0 + b * (m.x1 - m.x0); m.y1 = m.y0 + b * (m.y1 - m.y0); m.z1 = m.z0 + b * (m.z1 - m.z0);
                    m.x0 = x0; m.y0 = y0; m.z0 = z0; m.e *= b - a;
                }
                if (plan.vsteps) {
                    for (const auto &[t0, t1] : clip_teeth(plan, li - 1, m.x0, m.y0, m.x1, m.y1, has_lo, lo, has_hi, hi)) {
                        if (t1 - t0 < 1. - 1e-6) ++clipped;
                        em.extrude(m.x0 + t0 * (m.x1 - m.x0), m.y0 + t0 * (m.y1 - m.y0),
                                   m.x0 + t1 * (m.x1 - m.x0), m.y0 + t1 * (m.y1 - m.y0), m.e * (t1 - t0), m.f,
                                   m.z0 + t0 * (m.z1 - m.z0), m.z0 + t1 * (m.z1 - m.z0));
                    }
                    continue;
                }
                double t0, t1;
                if (!clip_y(m.y0, m.y1, lo, hi, t0, t1))
                    continue;
                if (t1 - t0 < 1. - 1e-6) ++clipped;
                em.extrude(m.x0 + t0 * (m.x1 - m.x0), m.y0 + t0 * (m.y1 - m.y0),
                           m.x0 + t1 * (m.x1 - m.x0), m.y0 + t1 * (m.y1 - m.y0), m.e * (t1 - t0), m.f,
                           m.z0 + t0 * (m.z1 - m.z0), m.z0 + t1 * (m.z1 - m.z0));
            }
        }
    };
    // Where segment k is printed on the bed: Revo OS scans the bed mesh only there, on clean belt behind the part
    // the advance has just moved forward (BELT_ADVANCE MESH=x0,y0,x1,y1, nozzle coordinates).
    double x_min = std::numeric_limits<double>::max(), x_max = std::numeric_limits<double>::lowest();
    if (layers.size() > 1)
        for (const Item &it : layers[1].items)
            if (it.is_move) {
                x_min = std::min({x_min, it.move.x0, it.move.x1});
                x_max = std::max({x_max, it.move.x0, it.move.x1});
            }
    auto mesh_area = [&](size_t k) -> std::string {
        if (x_min > x_max || advance_gcode.find("BELT_ADVANCE") == std::string::npos)
            return {};
        const double y0 = plan.bed_y_min + plan.seam;
        const double y1 = std::min(y0 + plan.advance, y_back + plan.bed_y_min - y_front - double(k) * plan.advance);
        if (y1 <= y0)
            return {};
        char b[96];
        std::snprintf(b, sizeof(b), " MESH=%.1f,%.1f,%.1f,%.1f", x_min + plan.x_shift, y0, x_max + plan.x_shift, y1);
        return b;
    };
    auto emit_advance = [&](size_t next) {
        const double safe_z = part_height + config.num("flat_belt_lift");
        out << "; FLAT_BELT_ADVANCE\n";
        em.lift_to(safe_z);
        std::string g = advance_gcode;
        while (!g.empty() && g.back() == '\n')
            g.pop_back();
        if (const std::string m = mesh_area(next); !m.empty()) {
            // the area goes on the BELT_ADVANCE line itself
            const size_t p = g.find("BELT_ADVANCE");
            const size_t e = g.find('\n', p);
            g.insert(e == std::string::npos ? g.size() : e, m);
        }
        out << g << "\n";
        em.approach_from_above(safe_z);
    };

    if (endless) {
        // The first segment has the part's front end. Every later one is the same middle
        // segment at the same place on the bed (the belt has carried the rest forward), so it is
        // written once and repeated by Klipper's [sdcard_loop] until the print is stopped, or
        // flat_belt_endless_count times. SDCARD_LOOP_DESIST ends it after the current segment.
        // The loop runs until stopped: FLAT_BELT_UNIT_DONE ends it at the target, which the printer can change.
        out << "; FLAT_BELT_SEGMENT 1\n";
        emit_segment(0);
        em.retract(); // the loop body starts and ends retracted, so every pass sees the same state
        out << "FLAT_BELT_UNIT_DONE\n";
        out << "SDCARD_LOOP_BEGIN COUNT=0\n";
        emit_advance(1);
        out << "; FLAT_BELT_SEGMENT REPEAT\n";
        emit_segment(1);
        em.retract();
        out << "FLAT_BELT_UNIT_DONE\n";
        out << "SDCARD_LOOP_END\n";
    } else {
        for (size_t k = 0; k < n_seg; ++k) {
            out << "; FLAT_BELT_SEGMENT " << (k + 1) << "/" << n_seg << "\n";
            emit_segment(k);
            out << "FLAT_BELT_UNIT_DONE\n";
            if (k + 1 < n_seg)
                emit_advance(k + 1);
        }
    }
    em.retract();
    out << "; FLAT_BELT_CLIPPED_PATHS " << clipped << "\n";
    return out.str();
}

std::string repeat_plates(const std::string                         &layers_gcode,
                          const Settings                            &config,
                          double                                     plate_height,
                          const std::function<std::string(double)>  &advance_gcode)
{
    std::vector<Layer> layers;
    double y_front, y_back;
    if (!parse_layers(layers_gcode, layers, y_front, y_back))
        return layers_gcode;
    // The printed plate moves forward by its depth plus the gap, so the next one prints on a clear bed.
    const double advance = y_back - y_front + config.num("flat_belt_object_gap");
    const int    copies  = std::max(0, int(config.num("flat_belt_copies")));

    const double retract   = config.num("retraction_length", 0, 0.8);
    const double retract_f = 60. * config.num("retraction_speed", 0, 30.);
    const double travel_v  = config.num("travel_speed", 0, 150.);
    const double travel_f  = 60. * (std::isfinite(travel_v) && travel_v > 0. ? travel_v : 150.);
    const double safe_z    = plate_height + config.num("flat_belt_lift");

    std::ostringstream out;
    for (const Item &it : layers.front().items)
        if (!it.is_move)
            out << it.raw << "\n";
    // Revo OS (FLAT_BELT_INFO in revo.cfg): the screen counts plates, and the printer can change how many.
    {
        char info[256];
        std::snprintf(info, sizeof(info),
                      "FLAT_BELT_INFO MODE=plates TARGET=%d LOOP=1 FILE_UNITS=1 ADVANCE=%.3f UNIT=plate ENDLESS=%d SEGMENTS=%d\n",
                      copies, advance, copies == 0 ? 1 : 0, copies);
        out << info;
    }
    // Every plate is the same text: it starts and ends retracted, lifted to safe_z.
    {
        Emitter em(out, retract, retract_f, travel_f);
        em.retract();
    }
    std::ostringstream plate_out;
    {
        Emitter em(plate_out, retract, retract_f, travel_f);
        em.assume_retracted();
        em.lift_to(safe_z);
        em.approach_from_above(safe_z);
        for (size_t li = 1; li < layers.size(); ++li) {
            em.set_layer_z(layers[li].z);
            for (const Item &it : layers[li].items) {
                if (!it.is_move)
                    plate_out << it.raw << "\n";
                else
                    em.extrude(it.move.x0, it.move.y0, it.move.x1, it.move.y1, it.move.e, it.move.f, it.move.z0, it.move.z1);
            }
        }
        em.lift_to(safe_z);
    }
    std::string advance_block = "; FLAT_BELT_ADVANCE\n" + advance_gcode(advance);
    if (!advance_block.empty() && advance_block.back() != '\n')
        advance_block += '\n';

    // One plate repeated by Klipper's [sdcard_loop] until stopped; FLAT_BELT_UNIT_DONE ends the loop when
    // the printer's target (flat_belt_copies, 0 = until stopped, changeable while printing) is reached. The
    // belt carries every plate forward when it is done, the last one included.
    out << "SDCARD_LOOP_BEGIN COUNT=0\n; FLAT_BELT_PLATE REPEAT\n" << plate_out.str() << "FLAT_BELT_UNIT_DONE\n"
        << advance_block << "SDCARD_LOOP_END\n";
    return out.str();
}


} // namespace belt
} // namespace revo

namespace revo {
namespace belt {

static std::string unescape(const std::string &s)
{
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char c = s[++i];
            o += c == 'n' ? '\n' : c;
        } else
            o += s[i];
    }
    return o;
}

// The slicer ends the last layer's path after the block (the final retract and wipe) in its own frame, not
// shifted onto the bed: a long part's wipe lands far beyond the bed and stops the print with "Move out of range".
// Those moves keep their retraction and Z but lose X/Y, up to the first line that is not a plain move or comment.
static std::string strip_trailing_xy(std::string tail)
{
    size_t a = 0;
    while (a < tail.size()) {
        size_t b = tail.find('\n', a);
        if (b == std::string::npos)
            b = tail.size();
        std::string line = tail.substr(a, b - a);
        const bool move = line.rfind("G1 ", 0) == 0 || line.rfind("G0 ", 0) == 0;
        if (!move && !line.empty() && line[0] != ';' && line.rfind("EXCLUDE_OBJECT", 0) != 0 && line != "G1")
            break;
        if (move) {
            std::string kept;
            std::istringstream words(line);
            for (std::string w; words >> w;)
                if (w[0] != 'X' && w[0] != 'Y')
                    kept += (kept.empty() ? "" : " ") + w;
            tail.replace(a, b - a, kept);
            b = a + kept.size();
        }
        a = b + 1;
    }
    return tail;
}

bool process(std::string &gcode, const Settings &config)
{
    const std::string start_tag = "; REVO_BELT_START\n", header_end = "; REVO_BELT_HEADER_END\n",
                      end_tag   = "; REVO_BELT_END\n";
    const size_t s = gcode.find(start_tag);
    if (s == std::string::npos)
        return false;
    const size_t h = gcode.find(header_end, s);
    const size_t e = gcode.find(end_tag, s);
    if (h == std::string::npos || e == std::string::npos || e < h)
        throw std::runtime_error("Belt block is incomplete.");

    std::map<std::string, std::string> kv;
    {
        std::istringstream in(gcode.substr(s + start_tag.size(), h - s - start_tag.size()));
        const std::string  tag = "; revo_belt_";
        for (std::string line; std::getline(in, line);)
            if (line.rfind(tag, 0) == 0)
                if (const size_t eq = line.find(" = "); eq != std::string::npos)
                    kv[line.substr(tag.size(), eq - tag.size())] = line.substr(eq + 3);
    }
    auto num = [&](const char *k) { return std::atof(kv[k].c_str()); };
    const std::string layers  = gcode.substr(h + header_end.size(), e - h - header_end.size());
    const std::string advance = unescape(kv["advance_gcode"]);
    std::string       out;
    if (kv["mode"] == "plates") {
        out = repeat_plates(layers, config, num("height"), [&](double adv) {
            // The slicer filled the advance G-code with a stand-in distance; the real one is known only here.
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.3f", adv);
            std::string g = advance;
            for (size_t p = g.find("987654"); p != std::string::npos; p = g.find("987654", p + 1))
                g.replace(p, 6, buf);
            return g;
        });
    } else {
        LongPartsPlan plan;
        plan.steps       = num("steps") != 0.;
        plan.vsteps      = num("vsteps") != 0.;
        plan.tooth_width = num("tooth_width");
        plan.tooth_depth = num("tooth_depth");
        plan.tooth_shift = num("tooth_shift");
        plan.tan_alpha   = num("tan_alpha");
        plan.step        = num("step");
        plan.step_height = num("step_height"); // 0 when an older slicer left it out
        plan.seam        = num("seam");
        plan.advance     = num("advance");
        plan.bed_y_min   = num("bed_y_min");
        plan.x_origin    = num("x_origin");
        plan.x_shift     = num("x_shift"); // 0 when an older slicer left it out
        plan.cloth       = num("cloth") != 0.;
        plan.overlap     = num("overlap");
        plan.cell        = num("cell");
        Part part;
        part.defined = num("part_defined") != 0.;
        part.y_min   = num("part_y_min");
        part.y_max   = num("part_y_max");
        out = segment_long_parts(layers, plan, config, num("height"), part, advance);
    }
    gcode = gcode.substr(0, s) + out + strip_trailing_xy(gcode.substr(e + end_tag.size()));
    return true;
}

} // namespace belt
} // namespace revo
