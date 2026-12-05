#include "NonPlanar.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "GCodeWriter.hpp"
#include "HotendModel.hpp"
#include "PrintConfig.hpp"
#include "I18N.hpp"
#include "LocalesUtils.hpp"
#include "format.hpp"
#include "libslic3r.h"

namespace Slic3r {

std::vector<Vec2d> toolhead_profile(const PrintConfig &config)
{
    if (config.hotend_model.value != HotendModel::Custom)
        return hotend_profile(config.hotend_model.value);
    return config.nozzle_shape.values;
}

double nozzle_clearance_angle_deg(const std::vector<Vec2d> &shape, double clearance_z, double clearance_y, double max_rise)
{
    double angle = -1.;
    for (const Vec2d &p : shape)
        // A part of the toolhead higher above the tip than the curved layers ever rise can never touch them.
        if (p.x() > EPSILON && p.y() > EPSILON && p.y() < max_rise) {
            const double a = std::atan2(p.y(), p.x());
            angle          = angle < 0. ? a : std::min(angle, a);
        }
    if (angle < 0.)
        angle = std::atan2(clearance_z, clearance_y);
    return angle * 180. / PI;
}


std::shared_ptr<NonPlanarField> NonPlanarField::build(const std::vector<indexed_triangle_set> &parts,
                                                      const NonPlanarParams                   &params,
                                                      std::string                             &error)
{
    Vec2d bb_min(std::numeric_limits<double>::max(), std::numeric_limits<double>::max());
    Vec2d bb_max = -bb_min;
    for (const indexed_triangle_set &its : parts)
        for (const stl_vertex &v : its.vertices) {
            bb_min = bb_min.cwiseMin(Vec2d(v.x(), v.y()));
            bb_max = bb_max.cwiseMax(Vec2d(v.x(), v.y()));
        }
    if (bb_min.x() > bb_max.x()) {
        error = _u8L("Non-planar layers: the object is empty.");
        return nullptr;
    }

    auto field            = std::make_shared<NonPlanarField>();
    field->m_cell         = params.cell;
    field->m_z_base       = params.z_base;
    field->m_layer_height = params.layer_height;
    if (params.conical_angle != 0. || params.overhang_lean) {
        const double angle = params.overhang_lean ? params.max_angle_deg :
                                                    std::clamp(params.conical_angle, -params.max_angle_deg, params.max_angle_deg);
        field->m_conical   = true;
        // A chamfer distance grows up to 1.0824 times faster than the true one: keep the lean within the angle.
        field->m_tan       = std::tan(angle * PI / 180.) / (params.overhang_lean ? 1.0824 : 1.);
        field->m_center    = 0.5 * (bb_min + bb_max) + params.conical_offset;
        field->m_ring      = std::max(0., params.conical_ring);
        if (params.overhang_lean)
            field->build_footprint_distance(parts, bb_min, bb_max, params);
        double r_max = 0.;
        for (const indexed_triangle_set &its : parts)
            for (const stl_vertex &v : its.vertices)
                r_max = std::max(r_max, -field->cone_shift(Vec2d(v.x(), v.y())) / std::abs(field->m_tan));
        // In the ramp the layers are 1 + s / R times as thick: keep that within half a layer either way
        // and inside the nozzle's layer height limits.
        double room = 0.5;
        if (field->m_tan > 0. && params.min_thickness > 0.)
            room = std::min(room, 1. - params.min_thickness / params.layer_height);
        if (field->m_tan < 0. && params.max_thickness > 0.)
            room = std::min(room, params.max_thickness / params.layer_height - 1.);
        const double rise = r_max * std::abs(field->m_tan);
        if (rise > EPSILON && room < 0.05) {
            // TRN Non-planar layers, conical mode. %1%: layer height in mm.
            error = format(_u8L("Non-planar layers: conical layers need room to grow thinner and thicker than the layer height (%1% mm). "
                                "Pick a layer height between the printer's layer height limits."),
                           float_to_string_decimal_point(params.layer_height, 3));
            return nullptr;
        }
        // A whole number of layers, so the ramp ends on a layer boundary.
        field->m_ramp  = std::max(1., std::ceil(rise / room / params.layer_height - EPSILON)) * params.layer_height;
        // Height of the flattened object: cones lowered outwards lift the outer columns in the flat frame.
        field->m_top = params.z_base;
        for (const indexed_triangle_set &its : parts)
            for (const stl_vertex &v : its.vertices)
                field->m_top = std::max(field->m_top, field->flatten_z(Vec2d(v.x(), v.y()), double(v.z())));
        field->m_k_min = field->m_tan > 0. ? 1. - rise / field->m_ramp : 1.;
        field->m_k_max = field->m_tan < 0. ? 1. + rise / field->m_ramp : 1.;
        return field;
    }
    const double cell     = params.cell;
    const double margin   = 2. * cell;
    field->m_origin       = bb_min - Vec2d(margin, margin);
    const int nx = field->m_nx = int(std::ceil((bb_max.x() - bb_min.x() + 2. * margin) / cell)) + 1;
    const int ny = field->m_ny = int(std::ceil((bb_max.y() - bb_min.y() + 2. * margin) / cell)) + 1;
    const double inf = std::numeric_limits<double>::infinity();

    // Top of the model seen from above: the highest up-facing triangle over each grid node.
    std::vector<double> h(size_t(nx) * ny, -inf);
    // The same planes extended 1.5 cells past the triangle edges: continues the top surface just outside
    // the footprint, so the edge columns interpolate k from a continued surface.
    std::vector<double> h_ext(h.size(), -inf);
    const double        reach = 1.5 * cell;
    for (const indexed_triangle_set &its : parts)
        for (const stl_triangle_vertex_indices &tri : its.indices) {
            const Vec3d a = its.vertices[tri(0)].cast<double>(), b = its.vertices[tri(1)].cast<double>(),
                        c = its.vertices[tri(2)].cast<double>();
            const double d = (b.y() - c.y()) * (a.x() - c.x()) + (c.x() - b.x()) * (a.y() - c.y());
            if (d <= 1e-12) // facing down, vertical or degenerate
                continue;
            const int i0 = std::max(0, int(std::floor((std::min({a.x(), b.x(), c.x()}) - reach - field->m_origin.x()) / cell)));
            const int i1 = std::min(nx - 1, int(std::ceil((std::max({a.x(), b.x(), c.x()}) + reach - field->m_origin.x()) / cell)));
            const int j0 = std::max(0, int(std::floor((std::min({a.y(), b.y(), c.y()}) - reach - field->m_origin.y()) / cell)));
            const int j1 = std::min(ny - 1, int(std::ceil((std::max({a.y(), b.y(), c.y()}) + reach - field->m_origin.y()) / cell)));
            // Barycentric tolerance equal to `reach`: l_k is the distance to the opposite edge over the altitude.
            const double len_a = (b - c).head<2>().norm(), len_b = (c - a).head<2>().norm(), len_c = (a - b).head<2>().norm();
            const double t1 = reach * len_a / d, t2 = reach * len_b / d, t3 = reach * len_c / d;
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i) {
                    const double x  = field->m_origin.x() + i * cell, y = field->m_origin.y() + j * cell;
                    const double l1 = ((b.y() - c.y()) * (x - c.x()) + (c.x() - b.x()) * (y - c.y())) / d;
                    const double l2 = ((c.y() - a.y()) * (x - c.x()) + (a.x() - c.x()) * (y - c.y())) / d;
                    const double l3 = 1. - l1 - l2;
                    if (l1 < -t1 || l2 < -t2 || l3 < -t3)
                        continue;
                    const double z  = l1 * a.z() + l2 * b.z() + l3 * c.z();
                    double      &he = h_ext[size_t(j) * nx + i];
                    he = std::max(he, z);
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
    const double slope = std::tan(params.max_angle_deg * PI / 180.);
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
        error = format(_u8L("Non-planar layers: the top of the object comes too close to the flat base (%1% mm). "
                            "Non-planar layers need an object whose top is at least two layers above the base everywhere."),
                       params.z_base);
        return nullptr;
    }
    // Every column gets the same number of curved layers, so a curved layer is (g - z_base) / count thick.
    // Balance the thinnest and the thickest layers within the nozzle's layer height limits. Where the top still asks
    // for thinner or thicker layers than the nozzle prints (a top that comes close to the base, a tall peak), the
    // layers keep the nearest thickness the nozzle allows: the curved layers stop following the top there and the
    // top gets ordinary steps, while the rest of the object stays curved.
    const double g_lo       = std::max(g_min, 2. * params.layer_height);
    const double count_best = std::max(1., std::round(std::sqrt(g_lo * g_max) / params.layer_height));
    const double count_lo   = params.max_thickness > 0. ? std::ceil(g_max / params.max_thickness - EPSILON) : 1.;
    const double count_hi   = params.min_thickness > 0. ? std::floor(g_lo / params.min_thickness + EPSILON) : count_best;
    const double count      = count_lo > std::max(count_hi, 1.) ? count_best
                                                                 : std::clamp(count_best, std::max(count_lo, 1.), std::max(count_hi, 1.));
    const double span       = count * params.layer_height;
    const double k_lo       = params.min_thickness > 0. ? params.min_thickness / params.layer_height : 0.25;
    const double k_hi       = params.max_thickness > 0. ? params.max_thickness / params.layer_height : 2.;
    field->m_top = params.z_base + span;
    field->m_k.resize(h.size());
    field->m_k_min = inf;
    field->m_k_max = -inf;
    size_t top_nodes = 0, clamped_nodes = 0;
    for (size_t n = 0; n < h.size(); ++n) {
        const double k = (g[n] - params.z_base) / span;
        field->m_k[n]  = std::clamp(k, k_lo, std::max(k_hi, k_lo));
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
            a += PI;
        field->m_slope_direction = a;
    }
    return field;
}

// Overhang lean: m_k becomes the distance (mm) of every grid node from the footprint of the first layers,
// the nodes where the model has material at or below z_base. A chamfer distance (steps 1 and sqrt 2) never
// grows faster than 1 per mm, so the layers it lowers stay within the clearance angle.
void NonPlanarField::build_footprint_distance(const std::vector<indexed_triangle_set> &parts, const Vec2d &bb_min,
                                              const Vec2d &bb_max, const NonPlanarParams &params)
{
    m_lean            = true;
    const double cell = m_cell;
    m_origin          = bb_min - Vec2d(2. * cell, 2. * cell);
    const int nx = m_nx = int(std::ceil((bb_max.x() - bb_min.x() + 4. * cell) / cell)) + 1;
    const int ny = m_ny = int(std::ceil((bb_max.y() - bb_min.y() + 4. * cell) / cell)) + 1;
    const double inf = std::numeric_limits<double>::infinity();
    m_k.assign(size_t(nx) * ny, inf);
    const double z_max = params.z_base + EPSILON;
    for (const indexed_triangle_set &its : parts)
        for (const stl_triangle_vertex_indices &tri : its.indices) {
            const Vec3d a = its.vertices[tri(0)].cast<double>(), b = its.vertices[tri(1)].cast<double>(),
                        c = its.vertices[tri(2)].cast<double>();
            if (std::min({a.z(), b.z(), c.z()}) > z_max)
                continue;
            const double d = (b.y() - c.y()) * (a.x() - c.x()) + (c.x() - b.x()) * (a.y() - c.y());
            if (std::abs(d) <= 1e-12) // vertical or degenerate: its foot lies on the edge of a face that counts
                continue;
            const int i0 = std::max(0, int(std::floor((std::min({a.x(), b.x(), c.x()}) - m_origin.x()) / cell)));
            const int i1 = std::min(nx - 1, int(std::ceil((std::max({a.x(), b.x(), c.x()}) - m_origin.x()) / cell)));
            const int j0 = std::max(0, int(std::floor((std::min({a.y(), b.y(), c.y()}) - m_origin.y()) / cell)));
            const int j1 = std::min(ny - 1, int(std::ceil((std::max({a.y(), b.y(), c.y()}) - m_origin.y()) / cell)));
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i) {
                    const double x  = m_origin.x() + i * cell, y = m_origin.y() + j * cell;
                    const double l1 = ((b.y() - c.y()) * (x - c.x()) + (c.x() - b.x()) * (y - c.y())) / d;
                    const double l2 = ((c.y() - a.y()) * (x - c.x()) + (a.x() - c.x()) * (y - c.y())) / d;
                    const double l3 = 1. - l1 - l2;
                    if (l1 < -1e-9 || l2 < -1e-9 || l3 < -1e-9)
                        continue;
                    if (l1 * a.z() + l2 * b.z() + l3 * c.z() <= z_max)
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

double NonPlanarField::k(const Vec2d &p) const
{
    return m_conical ? 1. : this->grid(p);
}

double NonPlanarField::grid(const Vec2d &p) const
{
    const double fx = std::clamp((p.x() - m_origin.x()) / m_cell, 0., double(m_nx - 1) - 1e-6);
    const double fy = std::clamp((p.y() - m_origin.y()) / m_cell, 0., double(m_ny - 1) - 1e-6);
    const int    i = int(fx), j = int(fy);
    const double u = fx - i, v = fy - j;
    auto at = [this](int i, int j) { return m_k[size_t(j) * m_nx + i]; };
    return at(i, j) * (1. - u) * (1. - v) + at(i + 1, j) * u * (1. - v) + at(i, j + 1) * (1. - u) * v + at(i + 1, j + 1) * u * v;
}

double NonPlanarField::flatten_z(const Vec2d &p, double z) const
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

double NonPlanarField::curve_z(const Vec2d &p, double z_flat) const
{
    if (z_flat <= m_z_base)
        return z_flat;
    if (m_conical)
        return z_flat + this->cone_shift(p) * std::min(1., (z_flat - m_z_base) / m_ramp);
    return m_z_base + (z_flat - m_z_base) * this->k(p);
}

double NonPlanarField::flow_scale(const Vec2d &p, double z_flat) const
{
    if (!m_conical)
        return this->k(p);
    // Thickness of the curved layer whose flat top is z_flat, over the flat layer height.
    return (this->curve_z(p, z_flat) - this->curve_z(p, z_flat - m_layer_height)) / m_layer_height;
}

void NonPlanarField::flatten(indexed_triangle_set &its, double max_edge) const
{
    // Split the long edges above the base. The decision depends on the edge alone, so both triangles
    // sharing an edge split it at the same midpoint and the mesh stays watertight.
    const double max_edge2 = max_edge * max_edge;
    const float  z_base    = float(m_z_base);
    auto needs_split = [&](int a, int b) {
        const stl_vertex &va = its.vertices[a], &vb = its.vertices[b];
        return std::max(va.z(), vb.z()) > z_base && (va.head<2>() - vb.head<2>()).cast<double>().squaredNorm() > max_edge2;
    };
    for (int iter = 0; iter < 24; ++iter) {
        std::unordered_map<uint64_t, int>        midpoints;
        std::vector<stl_triangle_vertex_indices> out;
        out.reserve(its.indices.size() * 2);
        bool split_any = false;
        auto mid = [&](int a, int b) {
            const uint64_t key = (uint64_t(std::min(a, b)) << 32) | uint64_t(std::max(a, b));
            auto it = midpoints.find(key);
            if (it != midpoints.end())
                return it->second;
            const stl_vertex m = (its.vertices[a] + its.vertices[b]) * 0.5f;
            its.vertices.push_back(m);
            const int id = int(its.vertices.size()) - 1;
            midpoints.emplace(key, id);
            return id;
        };
        for (const stl_triangle_vertex_indices &t : its.indices) {
            const int  v[3] = {t(0), t(1), t(2)};
            const bool s[3] = {needs_split(v[0], v[1]), needs_split(v[1], v[2]), needs_split(v[2], v[0])};
            const int  n    = int(s[0]) + int(s[1]) + int(s[2]);
            if (n == 0) {
                out.push_back(t);
                continue;
            }
            split_any = true;
            if (n == 3) {
                const int m0 = mid(v[0], v[1]), m1 = mid(v[1], v[2]), m2 = mid(v[2], v[0]);
                out.emplace_back(v[0], m0, m2);
                out.emplace_back(m0, v[1], m1);
                out.emplace_back(m2, m1, v[2]);
                out.emplace_back(m0, m1, m2);
            } else if (n == 1) {
                const int r = s[0] ? 0 : s[1] ? 1 : 2;
                const int p0 = v[r], p1 = v[(r + 1) % 3], p2 = v[(r + 2) % 3];
                const int m  = mid(p0, p1);
                out.emplace_back(p0, m, p2);
                out.emplace_back(m, p1, p2);
            } else {
                // Edge (p0, p1) stays, (p1, p2) and (p2, p0) are split.
                const int r = !s[0] ? 0 : !s[1] ? 1 : 2;
                const int p0 = v[r], p1 = v[(r + 1) % 3], p2 = v[(r + 2) % 3];
                const int m12 = mid(p1, p2), m20 = mid(p2, p0);
                out.emplace_back(p0, p1, m12);
                out.emplace_back(p0, m12, m20);
                out.emplace_back(m20, m12, p2);
            }
        }
        its.indices = std::move(out);
        if (!split_any)
            break;
    }
    // Interpolation leaves the flattened top a few hundredths off; snap it onto the top layer.
    const double snap = 0.25 * m_layer_height;
    for (stl_vertex &v : its.vertices) {
        double z = this->flatten_z(Vec2d(v.x(), v.y()), double(v.z()));
        if (!m_conical && z > m_top && z < m_top + snap)
            z = m_top;
        v.z() = float(z);
    }
}

// ---------------------------------------------------------------------------------------------

namespace {

struct GLine
{
    std::string_view cmd;
    std::string_view comment;
    bool             has[128] {};
    double           val[128] {};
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
        end = line.find_first_of(" \t", pos);
        std::string_view word = line.substr(pos, end == std::string_view::npos ? std::string_view::npos : end - pos);
        const char       axis = word[0];
        if (word.size() > 1 && axis > 0 && std::string_view("XYZEFIJR").find(axis) != std::string_view::npos) {
            out.has[int(axis)] = true;
            out.val[int(axis)] = std::strtod(std::string(word.substr(1)).c_str(), nullptr);
        }
    }
    return out;
}

} // namespace

NozzleClearance::NozzleClearance(std::vector<Vec2d> shape, double cell) : m_cell(cell)
{
    shape.erase(std::remove_if(shape.begin(), shape.end(), [](const Vec2d &p) { return p.x() <= EPSILON || p.y() < 0.; }),
                shape.end());
    if (shape.empty())
        return;
    std::sort(shape.begin(), shape.end(), [](const Vec2d &a, const Vec2d &b) { return a.x() < b.x(); });
    shape.insert(shape.begin(), Vec2d::Zero());
    auto z_at = [&shape](double d) {
        for (size_t i = 1; i < shape.size(); ++i)
            if (d <= shape[i].x()) {
                const double t = (d - shape[i - 1].x()) / std::max(EPSILON, shape[i].x() - shape[i - 1].x());
                return shape[i - 1].y() + t * (shape[i].y() - shape[i - 1].y());
            }
        return shape.back().y();
    };
    const double reach = shape.back().x();
    const int    n     = int(std::ceil(reach / cell));
    for (int dj = -n; dj <= n; ++dj)
        for (int di = -n; di <= n; ++di) {
            const double d = cell * std::hypot(double(di), double(dj));
            if (d <= reach)
                m_reach.push_back({di, dj, z_at(d)});
        }
}

double NozzleClearance::min_tip_z(const Vec2d &p) const
{
    double     need = -std::numeric_limits<double>::infinity();
    const int  i0 = int(std::floor(p.x() / m_cell + 0.5)), j0 = int(std::floor(p.y() / m_cell + 0.5));
    for (const Reach &r : m_reach)
        if (auto it = m_top.find(key(i0 + r.di, j0 + r.dj)); it != m_top.end())
            need = std::max(need, it->second - r.z);
    return need;
}

void NozzleClearance::printed(const Vec2d &p, double z)
{
    double &top = m_top.try_emplace(key(int(std::floor(p.x() / m_cell + 0.5)), int(std::floor(p.y() / m_cell + 0.5))),
                                    -std::numeric_limits<double>::infinity()).first->second;
    top = std::max(top, z);
}

NonPlanarGCode::NonPlanarGCode(std::shared_ptr<const NonPlanarField> field, bool relative_e, bool high_precision, double max_segment)
    : m_field(std::move(field)), m_relative_e(relative_e), m_high_precision(high_precision), m_max_segment(max_segment)
{}

std::string NonPlanarGCode::process_layer(const std::string &gcode, double print_z)
{
    const NonPlanarField &field = *m_field;
    std::string           out;
    out.reserve(gcode.size() + gcode.size() / 4);

    size_t begin = 0;
    while (begin < gcode.size()) {
        size_t eol = gcode.find('\n', begin);
        if (eol == std::string::npos)
            eol = gcode.size();
        const std::string_view line(gcode.data() + begin, eol - begin);
        begin = eol + 1;
        auto keep = [&out, &line]() { out.append(line.data(), line.size()); out += '\n'; };

        const GLine l = parse_line(line);
        if (l.cmd == "M82") { m_relative_e = false; keep(); continue; }
        if (l.cmd == "M83") { m_relative_e = true; keep(); continue; }
        if (l.cmd == "G92") {
            if (l.has_axis('E'))
                m_e_in = m_e_out = l.val[int('E')];
            keep();
            continue;
        }
        const bool linear = l.cmd == "G0" || l.cmd == "G1";
        const bool arc    = l.cmd == "G2" || l.cmd == "G3";
        if (!linear && !arc) {
            keep();
            continue;
        }

        const Vec2d  from = m_pos;
        const Vec2d  to(l.has_axis('X') ? l.val[int('X')] : m_pos.x(), l.has_axis('Y') ? l.val[int('Y')] : m_pos.y());
        const double z_from = m_z_cmd;
        const double z_to   = l.has_axis('Z') ? l.val[int('Z')] : m_z_cmd;
        // The layer change: the first Z command reaching this layer's height.
        if (l.has_axis('Z') && m_layer_z < print_z - EPSILON && z_to > print_z - EPSILON)
            m_layer_z = print_z;
        double de = 0.;
        if (l.has_axis('E'))
            de = m_relative_e ? l.val[int('E')] : l.val[int('E')] - m_e_in;
        // With absolute E the output stays verbatim until the first scaled extrusion.
        const bool e_synced = m_relative_e || m_e_out == m_e_in;
        m_pos   = to;
        m_z_cmd = z_to;
        if (l.has_axis('E') && !m_relative_e)
            m_e_in = l.val[int('E')];

        const bool curved = m_layer_z > field.z_base() + EPSILON;
        if (!curved && (e_synced || !l.has_axis('E'))) {
            if (l.has_axis('E'))
                m_e_out += de;
            keep();
            continue;
        }

        std::string comment(l.comment);
        while (!comment.empty() && comment.front() == ' ')
            comment.erase(comment.begin());
        if (comment.size() > 120)
            comment.clear();
        auto emit_e = [this](GCodeFormatter &w, double e) {
            m_e_out += e;
            w.emit_e(m_relative_e ? e : m_e_out);
        };
        auto curved_z = [&](const Vec2d &p_gcode, double z_cmd) {
            // A lift (z_cmd above the layer) rides on top of the curved layer.
            const Vec2d p = p_gcode - m_origin;
            return curved ? field.curve_z(p, m_layer_z) + (z_cmd - m_layer_z) : z_cmd;
        };

        if (arc) {
            GCodeFormatter w(m_high_precision);
            w.emit_string(std::string(l.cmd));
            if (l.has_axis('X')) w.emit_axis('X', to.x(), GCodeFormatter::xyz_digits(m_high_precision));
            if (l.has_axis('Y')) w.emit_axis('Y', to.y(), GCodeFormatter::xyz_digits(m_high_precision));
            if (l.has_axis('Z') || curved) w.emit_z(curved_z(to, z_to));
            if (l.has_axis('I')) w.emit_axis('I', l.val[int('I')], GCodeFormatter::xyz_digits(m_high_precision));
            if (l.has_axis('J')) w.emit_axis('J', l.val[int('J')], GCodeFormatter::xyz_digits(m_high_precision));
            if (l.has_axis('R')) w.emit_axis('R', l.val[int('R')], GCodeFormatter::xyz_digits(m_high_precision));
            if (l.has_axis('E')) emit_e(w, de > 0. && curved ? de * field.flow_scale(0.5 * (from + to) - m_origin, m_layer_z) : de);
            if (l.has_axis('F')) w.emit_f(l.val[int('F')]);
            w.emit_comment(true, comment);
            w.append_to(out);
            continue;
        }

        const double length = (to - from).norm();
        const bool   moves  = l.has_axis('X') || l.has_axis('Y');
        if (!curved || !moves || length < EPSILON) {
            // A pure Z, E or F command (or the flat part with absolute E): one line.
            GCodeFormatter w(m_high_precision);
            w.emit_string(std::string(l.cmd));
            if (l.has_axis('X')) w.emit_axis('X', to.x(), GCodeFormatter::xyz_digits(m_high_precision));
            if (l.has_axis('Y')) w.emit_axis('Y', to.y(), GCodeFormatter::xyz_digits(m_high_precision));
            if (l.has_axis('Z') || (curved && moves)) w.emit_z(curved_z(to, z_to));
            if (l.has_axis('E')) emit_e(w, de > 0. && curved && moves ? de * field.flow_scale(to - m_origin, m_layer_z) : de);
            if (l.has_axis('F')) w.emit_f(l.val[int('F')]);
            w.emit_comment(true, comment);
            w.append_to(out);
            continue;
        }

        // Follow the curved layer: split the move and give every piece its own Z and flow.
        const int pieces = std::max(1, int(std::ceil(length / m_max_segment)));
        for (int i = 1; i <= pieces; ++i) {
            const double t0 = double(i - 1) / pieces, t1 = double(i) / pieces;
            const Vec2d  p  = from + (to - from) * t1;
            const double zc = z_from + (z_to - z_from) * t1;
            GCodeFormatter w(m_high_precision);
            w.emit_string(std::string(l.cmd));
            w.emit_xy(p);
            double     z_out    = curved_z(p, zc);
            const bool extrudes = l.has_axis('E') && de > 0.;
            if (m_clearance && !m_clearance->empty()) {
                // The nozzle must stay above everything printed before. A travel is lifted over it; an extrusion
                // cannot move, so it is counted and the export warns.
                const double need = m_clearance->min_tip_z(p);
                if (!extrudes && z_out < need) {
                    z_out = need + 0.2;
                    ++m_lifted;
                } else if (extrudes && z_out < need - 0.05) {
                    if (m_collisions++ == 0) {
                        m_first_z  = m_layer_z;
                        m_first_xy = p;
                    }
                }
                if (extrudes)
                    m_clearance->printed(p, z_out);
            }
            w.emit_z(z_out);
            if (l.has_axis('E')) {
                double e = de / pieces;
                if (e > 0.) {
                    e *= field.flow_scale(from + (to - from) * (0.5 * (t0 + t1)) - m_origin, m_layer_z);
                    if (m_slope_flow > 0.) {
                        // the piece climbs or falls dz over its run seen from above
                        const Vec2d  q   = from + (to - from) * t0;
                        const double run = (p - q).norm();
                        const double dz  = curved_z(p, zc) - curved_z(q, z_from + (z_to - z_from) * t0);
                        if (run > EPSILON)
                            e *= 1. + m_slope_flow * (std::hypot(run, dz) / run - 1.);
                    }
                }
                emit_e(w, e);
            }
            if (i == 1 && l.has_axis('F'))
                w.emit_f(l.val[int('F')]);
            if (i == pieces)
                w.emit_comment(true, comment);
            w.append_to(out);
        }
    }
    return out;
}

} // namespace Slic3r
