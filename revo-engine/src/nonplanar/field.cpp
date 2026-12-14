// [r]evo engine – non-planar layers: the height field.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
#include "field.hpp"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <sstream>

namespace revo {
namespace nonplanar {

static std::string fmt3(double v)
{
    char b[32];
    std::snprintf(b, sizeof(b), "%.4f", v);
    return b;
}

std::shared_ptr<Field> Field::build(const std::vector<Mesh> &parts, const Params &params, std::string &error)
{
    V2 bb_min(std::numeric_limits<double>::max(), std::numeric_limits<double>::max());
    V2 bb_max = -bb_min;
    for (const Mesh &its : parts)
        for (const V3 &v : its.vertices) {
            bb_min = bb_min.cmin(V2(v.x, v.y));
            bb_max = bb_max.cmax(V2(v.x, v.y));
        }
    if (bb_min.x > bb_max.x) {
        error = "empty";
        return nullptr;
    }

    auto field            = std::make_shared<Field>();
    field->m_cell         = params.cell;
    field->m_z_base       = params.z_base;
    field->m_layer_height = params.layer_height;
    if (params.conical_angle != 0. || params.overhang_lean) {
        const double angle = params.overhang_lean ? params.max_angle_deg :
                                                    std::clamp(params.conical_angle, -params.max_angle_deg, params.max_angle_deg);
        field->m_conical   = true;
        // A chamfer distance grows up to 1.0824 times faster than the true one: keep the lean within the angle.
        field->m_tan       = std::tan(angle * kPi / 180.) / (params.overhang_lean ? 1.0824 : 1.);
        field->m_center    = 0.5 * (bb_min + bb_max) + params.conical_offset;
        field->m_ring      = std::max(0., params.conical_ring);
        if (params.overhang_lean)
            field->build_footprint_distance(parts, bb_min, bb_max, params);
        double r_max = 0.;
        for (const Mesh &its : parts)
            for (const V3 &v : its.vertices)
                r_max = std::max(r_max, -field->cone_shift(V2(v.x, v.y)) / std::abs(field->m_tan));
        // In the ramp the layers are 1 + s / R times as thick: keep that within half a layer either way
        // and inside the nozzle's layer height limits.
        double room = 0.5;
        if (field->m_tan > 0. && params.min_thickness > 0.)
            room = std::min(room, 1. - params.min_thickness / params.layer_height);
        if (field->m_tan < 0. && params.max_thickness > 0.)
            room = std::min(room, params.max_thickness / params.layer_height - 1.);
        const double rise = r_max * std::abs(field->m_tan);
        if (rise > kEps && room < 0.05) {
            // TRN Non-planar layers, conical mode. %1%: layer height in mm.
            error = "conical_room " + fmt3(params.layer_height);
            return nullptr;
        }
        // A whole number of layers, so the ramp ends on a layer boundary.
        field->m_ramp  = std::max(1., std::ceil(rise / room / params.layer_height - kEps)) * params.layer_height;
        // Height of the flattened object: cones lowered outwards lift the outer columns in the flat frame.
        field->m_top = params.z_base;
        for (const Mesh &its : parts)
            for (const V3 &v : its.vertices)
                field->m_top = std::max(field->m_top, field->flatten_z(V2(v.x, v.y), double(v.z)));
        field->m_k_min = field->m_tan > 0. ? 1. - rise / field->m_ramp : 1.;
        field->m_k_max = field->m_tan < 0. ? 1. + rise / field->m_ramp : 1.;
        return field;
    }
    const double cell     = params.cell;
    const double margin   = 2. * cell;
    field->m_origin       = bb_min - V2(margin, margin);
    const int nx = field->m_nx = int(std::ceil((bb_max.x - bb_min.x + 2. * margin) / cell)) + 1;
    const int ny = field->m_ny = int(std::ceil((bb_max.y - bb_min.y + 2. * margin) / cell)) + 1;
    const double inf = std::numeric_limits<double>::infinity();

    // Top of the model seen from above: the highest up-facing triangle over each grid node.
    std::vector<double> h(size_t(nx) * ny, -inf);
    // The same planes extended 1.5 cells past the triangle edges: continues the top surface just outside
    // the footprint, so the edge columns interpolate k from a continued surface.
    std::vector<double> h_ext(h.size(), -inf);
    const double        reach = 1.5 * cell;
    for (const Mesh &its : parts)
        for (const Tri &tri : its.indices) {
            const V3 a = its.vertices[tri[0]], b = its.vertices[tri[1]],
                        c = its.vertices[tri[2]];
            const double d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
            if (d <= 1e-12) // facing down, vertical or degenerate
                continue;
            const int i0 = std::max(0, int(std::floor((std::min({a.x, b.x, c.x}) - reach - field->m_origin.x) / cell)));
            const int i1 = std::min(nx - 1, int(std::ceil((std::max({a.x, b.x, c.x}) + reach - field->m_origin.x) / cell)));
            const int j0 = std::max(0, int(std::floor((std::min({a.y, b.y, c.y}) - reach - field->m_origin.y) / cell)));
            const int j1 = std::min(ny - 1, int(std::ceil((std::max({a.y, b.y, c.y}) + reach - field->m_origin.y) / cell)));
            // Barycentric tolerance equal to `reach`: l_k is the distance to the opposite edge over the altitude.
            const double len_a = hypot2(b, c), len_b = hypot2(c, a), len_c = hypot2(a, b);
            const double t1 = reach * len_a / d, t2 = reach * len_b / d, t3 = reach * len_c / d;
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i) {
                    const double x  = field->m_origin.x + i * cell, y = field->m_origin.y + j * cell;
                    const double l1 = ((b.y - c.y) * (x - c.x) + (c.x - b.x) * (y - c.y)) / d;
                    const double l2 = ((c.y - a.y) * (x - c.x) + (a.x - c.x) * (y - c.y)) / d;
                    const double l3 = 1. - l1 - l2;
                    if (l1 < -t1 || l2 < -t2 || l3 < -t3)
                        continue;
                    const double z  = l1 * a.z + l2 * b.z + l3 * c.z;
                    double      &he = h_ext[size_t(j) * nx + i];
                    // Past the triangle the plane is extrapolated; a thin sliver along the edge of the top
                    // (common where a top meets a wall) tilts steeply, so keep the continued surface within
                    // the triangle's own heights or the edge columns get spikes.
                    he = std::max(he, std::clamp(z, std::min({a.z, b.z, c.z}), std::max({a.z, b.z, c.z})));
                    if (l1 < -1e-9 || l2 < -1e-9 || l3 < -1e-9)
                        continue;
                    double &hz = h[size_t(j) * nx + i];
                    hz = std::max(hz, z);
                }
        }

    // Bridge narrow gaps in the top (morphological closing of the height map over the footprint). Nodes
    // outside the footprint are ignored, so slots that run out to the edge of the top are bridged too.
    if (params.gap_width > 0.) {
        const int r = std::max(1, int(std::ceil(0.5 * params.gap_width / cell)));
        auto pass = [&](const std::vector<double> &in, bool dilate) {
            std::vector<double> out = in;
            for (int j = 0; j < ny; ++j)
                for (int i = 0; i < nx; ++i) {
                    const size_t n = size_t(j) * nx + i;
                    if (!std::isfinite(h[n]))
                        continue;
                    double v = in[n];
                    for (int dj = -r; dj <= r; ++dj)
                        for (int di = -r; di <= r; ++di) {
                            const int ii = i + di, jj = j + dj;
                            if (di * di + dj * dj > r * r || ii < 0 || jj < 0 || ii >= nx || jj >= ny ||
                                !std::isfinite(h[size_t(jj) * nx + ii]))
                                continue;
                            const double w = in[size_t(jj) * nx + ii];
                            v = dilate ? std::max(v, w) : std::min(v, w);
                        }
                    out[n] = v;
                }
            return out;
        };
        h = pass(pass(h, true), false);
    }

    // g: the top brought to the toolhead slope. Two surfaces stay within the slope and touch the top wherever the top
    // itself is gentle enough:
    //   lower envelope  min_q h(q) + tan(angle) |p - q|   (<= h: a pit or the foot of a steep wall pulls the layers down)
    //   upper envelope  max_q h(q) - tan(angle) |p - q|   (>= h: a peak or the top of a steep wall pulls them up)
    // Where the top is too steep, the curved layers leave it and that part of the top gets ordinary steps; with one
    // envelope the steep part spoils its surroundings, with the other it stays local. A funnel that drops to a thin lip
    // pulls the lower envelope down over the whole part, but the upper one only over the steep funnel. The envelope
    // that follows more of the top is used.
    // Chamfer distance over 16 directions, forward and backward sweeps until nothing changes.
    const double slope = std::tan(params.max_angle_deg * kPi / 180.);
    struct Offset { int dx, dy; double w; };
    std::vector<Offset> offsets;
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx)
            if ((dx != 0 || dy != 0) && std::abs(dx) + std::abs(dy) < 4 && !(std::abs(dx) == 2 && std::abs(dy) == 2) &&
                !(std::abs(dx) == 2 && dy == 0) && !(dx == 0 && std::abs(dy) == 2))
                offsets.push_back({dx, dy, slope * cell * std::hypot(double(dx), double(dy))});
    // sign = +1: lower envelope of h; sign = -1: upper envelope (the lower envelope of -h, negated).
    auto envelope = [&](double sign) {
        std::vector<double> e(h.size());
        for (size_t n = 0; n < h.size(); ++n)
            e[n] = std::isfinite(h[n]) ? sign * h[n] : inf;
        auto relax = [&](int i, int j) {
            double &gc = e[size_t(j) * nx + i];
            bool    changed = false;
            for (const Offset &o : offsets) {
                const int ii = i + o.dx, jj = j + o.dy;
                if (ii < 0 || jj < 0 || ii >= nx || jj >= ny)
                    continue;
                const double cand = e[size_t(jj) * nx + ii] + o.w;
                if (cand < gc - 1e-12) {
                    gc      = cand;
                    changed = true;
                }
            }
            return changed;
        };
        for (int pass = 0; pass < 4 * (nx + ny); ++pass) {
            bool changed = false;
            for (int j = 0; j < ny; ++j)
                for (int i = 0; i < nx; ++i)
                    changed |= relax(i, j);
            for (int j = ny - 1; j >= 0; --j)
                for (int i = nx - 1; i >= 0; --i)
                    changed |= relax(i, j);
            if (!changed)
                break;
        }
        for (double &v : e)
            v = std::isfinite(v) ? sign * v : inf;
        return e;
    };
    std::vector<double> g     = envelope(1.);
    std::vector<double> upper = envelope(-1.);
    {
        // Nodes of the top that a surface misses by more than half a layer.
        size_t off_lower = 0, off_upper = 0, nodes = 0;
        for (size_t n = 0; n < h.size(); ++n)
            if (std::isfinite(h[n])) {
                ++nodes;
                off_lower += h[n] - g[n] > 0.5 * params.layer_height;
                off_upper += upper[n] - h[n] > 0.5 * params.layer_height;
            }
        if (off_upper + nodes / 50 < off_lower)
            g.swap(upper);
    }

    // Around the footprint the envelope rises away from the object, which would bend the outermost
    // columns of the object as well (k is interpolated between grid nodes). Extend the edge outwards instead.
    {
        std::vector<char> filled(h.size());
        for (size_t n = 0; n < h.size(); ++n) {
            filled[n] = std::isfinite(h[n]) || std::isfinite(h_ext[n]);
            if (!std::isfinite(h[n]) && std::isfinite(h_ext[n]))
                g[n] = h_ext[n];
        }
        // A wall triangle at a rounded corner can extrapolate far above the top; keep an edge node within the
        // envelope of its top neighbours so the outer wall does not jump there.
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                const size_t n = size_t(j) * nx + i;
                if (std::isfinite(h[n]) || !filled[n])
                    continue;
                double lo = inf, hi = -inf;
                for (int dj = -2; dj <= 2; ++dj)
                    for (int di = -2; di <= 2; ++di) {
                        const int ii = i + di, jj = j + dj;
                        if (ii >= 0 && jj >= 0 && ii < nx && jj < ny && std::isfinite(h[size_t(jj) * nx + ii])) {
                            lo = std::min(lo, g[size_t(jj) * nx + ii]);
                            hi = std::max(hi, g[size_t(jj) * nx + ii]);
                        }
                    }
                if (lo <= hi)
                    g[n] = std::clamp(g[n], lo, hi);
            }
        for (int pass = 0; pass < 8; ++pass) {
            std::vector<double> g_next      = g;
            std::vector<char>   filled_next = filled;
            bool                changed     = false;
            for (int j = 0; j < ny; ++j)
                for (int i = 0; i < nx; ++i) {
                    if (filled[size_t(j) * nx + i])
                        continue;
                    double sum = 0.;
                    int    cnt = 0;
                    for (int dj = -1; dj <= 1; ++dj)
                        for (int di = -1; di <= 1; ++di) {
                            const int ii = i + di, jj = j + dj;
                            if (ii >= 0 && jj >= 0 && ii < nx && jj < ny && filled[size_t(jj) * nx + ii]) {
                                sum += g[size_t(jj) * nx + ii];
                                ++cnt;
                            }
                        }
                    if (cnt > 0) {
                        g_next[size_t(j) * nx + i]      = sum / cnt;
                        filled_next[size_t(j) * nx + i] = 1;
                        changed                         = true;
                    }
                }
            g.swap(g_next);
            filled.swap(filled_next);
            if (!changed)
                break;
        }
    }

    double g_min = inf, g_max = -inf;
    for (size_t n = 0; n < h.size(); ++n)
        if (std::isfinite(h[n])) {
            g_min = std::min(g_min, g[n] - params.z_base);
            g_max = std::max(g_max, g[n] - params.z_base);
        }
    if (!(g_max > 2. * params.layer_height)) {
        error = "top_close " + fmt3(params.z_base);
        return nullptr;
    }
    // Every column gets the same number of curved layers, so a curved layer is (g - z_base) / count thick.
    // Balance the thinnest and the thickest layers within the nozzle's layer height limits. Where the top still asks
    // for thinner or thicker layers than the nozzle prints (a top that comes close to the base, a tall peak), the
    // layers keep the nearest thickness the nozzle allows: the curved layers stop following the top there and the
    // top gets ordinary steps, while the rest of the object stays curved.
    const double g_lo       = std::max(g_min, 2. * params.layer_height);
    const double count_best = std::max(1., std::round(std::sqrt(g_lo * g_max) / params.layer_height));
    const double count_lo   = params.max_thickness > 0. ? std::ceil(g_max / params.max_thickness - kEps) : 1.;
    const double count_hi   = params.min_thickness > 0. ? std::floor(g_lo / params.min_thickness + kEps) : count_best;
    const double count      = count_lo > std::max(count_hi, 1.) ? count_best
                                                                 : std::clamp(count_best, std::max(count_lo, 1.), std::max(count_hi, 1.));
    const double span       = count * params.layer_height;
    const double k_lo       = params.min_thickness > 0. ? params.min_thickness / params.layer_height : 0.25;
    const double k_hi       = params.max_thickness > 0. ? params.max_thickness / params.layer_height : 2.;
    field->m_top = params.z_base + span;
    field->m_k.resize(h.size());
    field->m_k_raw.clear();
    field->m_k_raw.reserve(h.size());
    field->m_k_min = inf;
    field->m_k_max = -inf;
    size_t top_nodes = 0, clamped_nodes = 0;
    for (size_t n = 0; n < h.size(); ++n) {
        const double k = (g[n] - params.z_base) / span;
        field->m_k[n]  = std::clamp(k, k_lo, std::max(k_hi, k_lo));
        field->m_k_raw.push_back(std::isfinite(k) ? k : field->m_k[n]);
        if (std::isfinite(h[n])) {
            ++top_nodes;
            clamped_nodes += field->m_k[n] != k;
            field->m_k_min = std::min(field->m_k_min, field->m_k[n]);
            field->m_k_max = std::max(field->m_k_max, field->m_k[n]);
        }
    }
    field->m_clamped_share = top_nodes > 0 ? double(clamped_nodes) / double(top_nodes) : 0.;
    // Dominant slope direction: gradients averaged as doubled angles, weighted by their squared length,
    // so opposite slopes of a ridge agree on the same line direction.
    double sxx = 0., sxy = 0., total = 0.;
    for (int j = 1; j + 1 < ny; ++j)
        for (int i = 1; i + 1 < nx; ++i) {
            const size_t n = size_t(j) * nx + i;
            if (!std::isfinite(h[n]) || !std::isfinite(h[n - 1]) || !std::isfinite(h[n + 1]) || !std::isfinite(h[n - nx]) ||
                !std::isfinite(h[n + nx]))
                continue;
            const double gx = (g[n + 1] - g[n - 1]) / (2. * cell), gy = (g[n + nx] - g[n - nx]) / (2. * cell);
            sxx += gx * gx - gy * gy;
            sxy += 2. * gx * gy;
            total += gx * gx + gy * gy;
        }
    // A dome slopes every way: no direction then (less than a third of the slope agrees).
    if (total > 1e-9 && std::hypot(sxx, sxy) > total / 3.) {
        double a = 0.5 * std::atan2(sxy, sxx);
        if (a < 0.)
            a += kPi;
        field->m_slope_direction = a;
    }
    return field;
}

// Overhang lean: m_k becomes the distance (mm) of every grid node from the footprint of the first layers,
// the nodes where the model has material at or below z_base. A chamfer distance (steps 1 and sqrt 2) never
// grows faster than 1 per mm, so the layers it lowers stay within the clearance angle.
void Field::build_footprint_distance(const std::vector<Mesh> &parts, const V2 &bb_min,
                                              const V2 &bb_max, const Params &params)
{
    m_lean            = true;
    const double cell = m_cell;
    m_origin          = bb_min - V2(2. * cell, 2. * cell);
    const int nx = m_nx = int(std::ceil((bb_max.x - bb_min.x + 4. * cell) / cell)) + 1;
    const int ny = m_ny = int(std::ceil((bb_max.y - bb_min.y + 4. * cell) / cell)) + 1;
    const double inf = std::numeric_limits<double>::infinity();
    m_k.assign(size_t(nx) * ny, inf);
    const double z_max = params.z_base + kEps;
    for (const Mesh &its : parts)
        for (const Tri &tri : its.indices) {
            const V3 a = its.vertices[tri[0]], b = its.vertices[tri[1]],
                        c = its.vertices[tri[2]];
            if (std::min({a.z, b.z, c.z}) > z_max)
                continue;
            const double d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
            if (std::abs(d) <= 1e-12) // vertical or degenerate: its foot lies on the edge of a face that counts
                continue;
            const int i0 = std::max(0, int(std::floor((std::min({a.x, b.x, c.x}) - m_origin.x) / cell)));
            const int i1 = std::min(nx - 1, int(std::ceil((std::max({a.x, b.x, c.x}) - m_origin.x) / cell)));
            const int j0 = std::max(0, int(std::floor((std::min({a.y, b.y, c.y}) - m_origin.y) / cell)));
            const int j1 = std::min(ny - 1, int(std::ceil((std::max({a.y, b.y, c.y}) - m_origin.y) / cell)));
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i) {
                    const double x  = m_origin.x + i * cell, y = m_origin.y + j * cell;
                    const double l1 = ((b.y - c.y) * (x - c.x) + (c.x - b.x) * (y - c.y)) / d;
                    const double l2 = ((c.y - a.y) * (x - c.x) + (a.x - c.x) * (y - c.y)) / d;
                    const double l3 = 1. - l1 - l2;
                    if (l1 < -1e-9 || l2 < -1e-9 || l3 < -1e-9)
                        continue;
                    if (l1 * a.z + l2 * b.z + l3 * c.z <= z_max)
                        m_k[size_t(j) * nx + i] = 0.;
                }
        }
    // Two-pass chamfer distance transform.
    const double diag = std::sqrt(2.) * cell;
    auto relax = [&](int i, int j, int di, int dj, double w) {
        const int ii = i + di, jj = j + dj;
        if (ii < 0 || jj < 0 || ii >= nx || jj >= ny)
            return;
        double &v = m_k[size_t(j) * nx + i];
        v = std::min(v, m_k[size_t(jj) * nx + ii] + w);
    };
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            relax(i, j, -1, 0, cell); relax(i, j, 0, -1, cell); relax(i, j, -1, -1, diag); relax(i, j, 1, -1, diag);
        }
    for (int j = ny - 1; j >= 0; --j)
        for (int i = nx - 1; i >= 0; --i) {
            relax(i, j, 1, 0, cell); relax(i, j, 0, 1, cell); relax(i, j, 1, 1, diag); relax(i, j, -1, 1, diag);
        }
    // No footprint at all (cannot happen for a printable object): no lean.
    for (double &v : m_k)
        if (!std::isfinite(v))
            v = 0.;
}

double Field::k(const V2 &p) const
{
    return m_conical ? 1. : this->grid(p);
}

double Field::grid(const V2 &p) const
{
    return this->grid_of(m_k, p);
}

bool Field::clamped(const V2 &p) const
{
    if (m_conical || m_k_raw.size() != m_k.size())
        return false;
    return std::abs(this->grid_of(m_k_raw, p) - this->grid_of(m_k, p)) > 1e-3;
}

double Field::surface_z(const V2 &p) const
{
    const std::vector<double> &v = m_k_raw.size() == m_k.size() ? m_k_raw : m_k;
    return m_z_base + (m_top - m_z_base) * this->grid_of(v, p);
}

double Field::grid_of(const std::vector<double> &grid, const V2 &p) const
{
    const double fx = std::clamp((p.x - m_origin.x) / m_cell, 0., double(m_nx - 1) - 1e-6);
    const double fy = std::clamp((p.y - m_origin.y) / m_cell, 0., double(m_ny - 1) - 1e-6);
    const int    i = int(fx), j = int(fy);
    const double u = fx - i, v = fy - j;
    auto at = [this, &grid](int i, int j) { return grid[size_t(j) * m_nx + i]; };
    return at(i, j) * (1. - u) * (1. - v) + at(i + 1, j) * u * (1. - v) + at(i, j + 1) * (1. - u) * v + at(i + 1, j + 1) * u * v;
}

double Field::flatten_z(const V2 &p, double z) const
{
    if (z <= m_z_base)
        return z;
    if (m_conical) {
        // Inverse of curve_z: linear inside the ramp, a plain shift above it.
        const double s = this->cone_shift(p);
        return z < m_z_base + m_ramp + s ? (z + s * m_z_base / m_ramp) / (1. + s / m_ramp) : z - s;
    }
    return m_z_base + (z - m_z_base) / this->k(p);
}

double Field::curve_z(const V2 &p, double z_flat) const
{
    if (z_flat <= m_z_base)
        return z_flat;
    if (m_conical)
        return z_flat + this->cone_shift(p) * std::min(1., (z_flat - m_z_base) / m_ramp);
    return m_z_base + (z_flat - m_z_base) * this->k(p);
}

double Field::flow_scale(const V2 &p, double z_flat) const
{
    if (!m_conical)
        return this->k(p);
    // Thickness of the curved layer whose flat top is z_flat, over the flat layer height.
    return (this->curve_z(p, z_flat) - this->curve_z(p, z_flat - m_layer_height)) / m_layer_height;
}

std::string Field::save() const
{
    std::ostringstream o;
    o.precision(17);
    o << "revo-nonplanar-field 1\n"
      << m_z_base << ' ' << m_top << ' ' << m_layer_height << ' ' << m_k_min << ' ' << m_k_max << ' ' << m_slope_direction << ' '
      << m_clamped_share << ' ' << m_ring << ' ' << int(m_conical) << ' ' << m_center.x << ' ' << m_center.y << ' ' << m_tan << ' '
      << m_ramp << ' ' << int(m_lean) << ' ' << m_origin.x << ' ' << m_origin.y << ' ' << m_cell << ' ' << m_nx << ' ' << m_ny << '\n';
    for (size_t i = 0; i < m_k.size(); ++i)
        o << m_k[i] << (i + 1 == m_k.size() || (i + 1) % 16 == 0 ? '\n' : ' ');
    // Appended after the version 1 grid, so readers of version 1 stop before it.
    if (m_k_raw.size() == m_k.size()) {
        o << "raw\n";
        for (size_t i = 0; i < m_k_raw.size(); ++i)
            o << m_k_raw[i] << (i + 1 == m_k_raw.size() || (i + 1) % 16 == 0 ? '\n' : ' ');
    }
    return o.str();
}

std::shared_ptr<Field> Field::load(const std::string &text)
{
    std::istringstream in(text);
    std::string        tag;
    int                version = 0, conical = 0, lean = 0;
    auto               f       = std::make_shared<Field>();
    in >> tag >> version;
    if (tag != "revo-nonplanar-field" || version != 1)
        return nullptr;
    in >> f->m_z_base >> f->m_top >> f->m_layer_height >> f->m_k_min >> f->m_k_max >> f->m_slope_direction >> f->m_clamped_share >>
        f->m_ring >> conical >> f->m_center.x >> f->m_center.y >> f->m_tan >> f->m_ramp >> lean >> f->m_origin.x >> f->m_origin.y >>
        f->m_cell >> f->m_nx >> f->m_ny;
    f->m_conical = conical != 0;
    f->m_lean    = lean != 0;
    f->m_k.resize(size_t(std::max(0, f->m_nx)) * size_t(std::max(0, f->m_ny)));
    for (double &v : f->m_k)
        in >> v;
    if (!in)
        return nullptr;
    std::string raw;
    if (in >> raw && raw == "raw") {
        f->m_k_raw.resize(f->m_k.size());
        for (double &v : f->m_k_raw)
            in >> v;
        if (!in)
            f->m_k_raw.clear();
    }
    return f;
}

} // namespace nonplanar
} // namespace revo
