#include "FillFlowLines.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/ClipperUtils.hpp"
#include "libslic3r/Polygon.hpp"
#include "libslic3r/libslic3r.h"

namespace Slic3r {

namespace {

// Marks with `value` the grid nodes inside `poly` (even-odd scanline over the node rows).
void rasterize(const Polygon &poly, double x0, double y0, double h, int nx, int ny, std::vector<int> &mask, int value)
{
    std::vector<double> xs;
    const size_t        n = poly.points.size();
    for (int j = 0; j < ny; ++j) {
        const double y = y0 + j * h;
        xs.clear();
        for (size_t i = 0; i < n; ++i) {
            const Vec2d a = unscale(poly.points[i]), b = unscale(poly.points[(i + 1) % n]);
            if ((a.y() <= y) != (b.y() <= y))
                xs.push_back(a.x() + (y - a.y()) * (b.x() - a.x()) / (b.y() - a.y()));
        }
        std::sort(xs.begin(), xs.end());
        for (size_t k = 0; k + 1 < xs.size(); k += 2) {
            const int i0 = std::max(0, int(std::ceil((xs[k] - x0) / h)));
            const int i1 = std::min(nx - 1, int(std::floor((xs[k + 1] - x0) / h)));
            for (int i = i0; i <= i1; ++i)
                mask[size_t(j) * nx + i] = value;
        }
    }
}

} // namespace

void FillFlowLines::_fill_surface_single(const FillParams              &params,
                                         unsigned int                   /* thickness_layers */,
                                         const std::pair<float, Point> &direction,
                                         ExPolygon                      expolygon,
                                         Polylines                     &polylines_out)
{
    // Lines run along X in the rotated frame; like the rectilinear fill, they run at the fill angle plus 90 degrees.
    const double angle = direction.first + 0.5 * M_PI;
    expolygon.rotate(-angle);
    const double spacing = this->spacing / std::max(params.density, 0.01f);
    if (spacing <= 0.)
        return;

    const BoundingBox bb = get_extents(expolygon.contour);
    const Vec2d       lo = unscale(bb.min), hi = unscale(bb.max);
    // Grid fine enough to follow the holes, capped so a large surface stays quick.
    double h = std::max(0.1, spacing / 2.);
    while ((hi.x() - lo.x()) * (hi.y() - lo.y()) / (h * h) > 250000.)
        h *= 1.25;
    const double x0 = lo.x() - 2. * h, y0 = lo.y() - 2. * h;
    const int    nx = int((hi.x() - lo.x()) / h) + 5, ny = int((hi.y() - lo.y()) / h) + 5;

    // -1 outside, 0 inside, k+1 inside hole k.
    std::vector<int> mask(size_t(nx) * ny, -1);
    rasterize(expolygon.contour, x0, y0, h, nx, ny, mask, 0);
    for (size_t k = 0; k < expolygon.holes.size(); ++k)
        rasterize(expolygon.holes[k], x0, y0, h, nx, ny, mask, int(k) + 1);

    // Stream function: psi = y outside the surface, harmonic inside, constant on each hole (the mean around it, so no
    // net flow passes through a hole). Solved by successive over-relaxation.
    // Waves: psi follows y - a sin(2 pi x / wavelength) (on the outer contour and as the source inside), so the lines wave across the part by a with
    // the same phase on every line and still flow around the holes. Where a wave slopes the lines come closer than the
    // spacing, so the wavelength stays at least 16 times the height of the waves: their sides stay below 22 degrees
    // and the lines at least 93% of the spacing apart.
    const double wave_a = std::max(0., this->flow_wave), wavelength = std::max(16. * wave_a, 6. * spacing);
    auto         wave   = [&](double x) { return wave_a > 0. ? wave_a * std::sin(2. * M_PI * x / wavelength) : 0.; };
    std::vector<double> psi(mask.size());
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i)
            psi[size_t(j) * nx + i] = y0 + j * h - wave(x0 + i * h);
    const size_t        holes = expolygon.holes.size();
    std::vector<double> hole_sum(holes), hole_cnt(holes);
    const double        omega = 1.9;
    std::vector<double> source(nx, 0.);
    if (wave_a > 0.)
        for (int i = 0; i < nx; ++i)
            source[i] = wave_a * std::pow(2. * M_PI / wavelength, 2) * std::sin(2. * M_PI * (x0 + i * h) / wavelength);
    for (int it = 0; it < 3000; ++it) {
        double change = 0.;
        for (int j = 1; j + 1 < ny; ++j)
            for (int i = 1; i + 1 < nx; ++i) {
                const size_t n = size_t(j) * nx + i;
                if (mask[n] != 0)
                    continue;
                // Poisson with the Laplacian of y - wave(x) as the source, so without holes psi is exactly y - wave(x).
                const double v = 0.25 * (psi[n - 1] + psi[n + 1] + psi[n - nx] + psi[n + nx] - h * h * source[i]);
                const double d = omega * (v - psi[n]);
                psi[n] += d;
                change = std::max(change, std::abs(d));
            }
        if (holes > 0 && it % 10 == 0) {
            std::fill(hole_sum.begin(), hole_sum.end(), 0.);
            std::fill(hole_cnt.begin(), hole_cnt.end(), 0.);
            for (int j = 1; j + 1 < ny; ++j)
                for (int i = 1; i + 1 < nx; ++i) {
                    const size_t n = size_t(j) * nx + i;
                    if (mask[n] != 0)
                        continue;
                    for (const size_t m : {n - 1, n + 1, n - nx, n + nx})
                        if (mask[m] > 0) {
                            hole_sum[mask[m] - 1] += psi[n];
                            hole_cnt[mask[m] - 1] += 1.;
                        }
                }
            for (size_t n = 0; n < mask.size(); ++n)
                if (mask[n] > 0 && hole_cnt[mask[n] - 1] > 0.)
                    psi[n] = hole_sum[mask[n] - 1] / hole_cnt[mask[n] - 1];
        }
        if (it > 50 && change < 1e-5 * spacing)
            break;
    }

    // Gradient magnitude at a node: how much closer than the spacing the level lines run there.
    auto grad = [&](double x, double y) {
        const int i = std::clamp(int((x - x0) / h), 1, nx - 2), j = std::clamp(int((y - y0) / h), 1, ny - 2);
        const size_t n = size_t(j) * nx + i;
        return 0.5 / h * std::hypot(psi[n + 1] - psi[n - 1], psi[n + nx] - psi[n - nx]);
    };

    // Level lines psi = level by marching squares. A crossing is keyed by its grid edge, so the segments chain up.
    const double first = lo.y() + 0.5 * spacing - this->flow_wave;
    const int    count = int((hi.y() + this->flow_wave - first) / spacing) + 1;
    Polylines    lines;
    for (int k = 0; k < count; ++k) {
        const double level = first + k * spacing;
        // Line k ends where the lines crowd more than its rank allows: odd lines first, then every 4th, ...
        int rank = 0;
        for (int kk = k; kk > 0 && (kk & 1) == 0 && rank < 6; kk >>= 1)
            ++rank;
        if (k == 0)
            rank = 6;
        const double crowd = 1.5 * double(1 << rank);

        std::unordered_map<int64_t, std::vector<int64_t>> adj;
        std::unordered_map<int64_t, Vec2d>                pos;
        auto edge_point = [&](int i, int j, bool vertical) -> int64_t {
            const int64_t key = (int64_t(j) * nx + i) * 2 + (vertical ? 1 : 0);
            if (pos.find(key) == pos.end()) {
                const size_t a = size_t(j) * nx + i, b = vertical ? a + nx : a + 1;
                const double t = (level - psi[a]) / (psi[b] - psi[a]);
                pos[key]       = vertical ? Vec2d(x0 + i * h, y0 + (j + t) * h) : Vec2d(x0 + (i + t) * h, y0 + j * h);
            }
            return key;
        };
        for (int j = 0; j + 1 < ny; ++j)
            for (int i = 0; i + 1 < nx; ++i) {
                const size_t n = size_t(j) * nx + i;
                // Skip cells entirely outside the surface.
                if (mask[n] < 0 && mask[n + 1] < 0 && mask[n + nx] < 0 && mask[n + nx + 1] < 0)
                    continue;
                const bool  a = psi[n] > level, b = psi[n + 1] > level, c = psi[n + nx + 1] > level, d = psi[n + nx] > level;
                std::vector<int64_t> pts;
                if (a != b) pts.push_back(edge_point(i, j, false));
                if (b != c) pts.push_back(edge_point(i + 1, j, true));
                if (c != d) pts.push_back(edge_point(i, j + 1, false));
                if (d != a) pts.push_back(edge_point(i, j, true));
                for (size_t p = 0; p + 1 < pts.size(); p += 2) {
                    adj[pts[p]].push_back(pts[p + 1]);
                    adj[pts[p + 1]].push_back(pts[p]);
                }
            }
        // Walk the chains, starting from the ends so open lines come out whole.
        std::unordered_map<int64_t, bool> used;
        auto walk = [&](int64_t start) {
            Polyline pl;
            int64_t  prev = -1, cur = start;
            while (true) {
                used[cur]    = true;
                const Vec2d p = pos[cur];
                if (grad(p.x(), p.y()) > crowd) {
                    if (pl.points.size() > 1)
                        lines.emplace_back(std::move(pl));
                    pl.points.clear();
                } else
                    pl.points.emplace_back(scaled(p));
                int64_t next = -1;
                for (int64_t q : adj[cur])
                    if (q != prev && !used[q]) {
                        next = q;
                        break;
                    }
                if (next < 0)
                    break;
                prev = cur;
                cur  = next;
            }
            if (pl.points.size() > 1)
                lines.emplace_back(std::move(pl));
        };
        for (auto &[key, nb] : adj)
            if (nb.size() == 1 && !used[key])
                walk(key);
        for (auto &[key, nb] : adj)
            if (!used[key])
                walk(key);
    }

    Polylines clipped = intersection_pl(lines, expolygon);
    for (Polyline &pl : clipped) {
        if (pl.length() < scale_(this->spacing))
            continue;
        pl.simplify(scale_(0.01));
        pl.rotate(angle);
        polylines_out.emplace_back(std::move(pl));
    }
}

} // namespace Slic3r
