// [r]evo engine – arranging parts on the bed, using the free space inside other parts.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// Every part is a silhouette: its outline seen from above with the holes that stay open through its whole height,
// so a part put into a hole has room at every height. The bed and the parts are rasters. Parts go in from the
// largest; each takes, among its turns and positions, the one that grows the box around the parts placed so far
// the least, which puts small parts into the holes of large ones. The whole layout is centred on the bed at the end.
#include "arrange.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace revo {
namespace arrange {

namespace {

struct P
{
    double x, y;
};
using Ring = std::vector<P>;

struct Item
{
    std::string       id;
    std::vector<Ring> rings;
    double            area = 0.;
};

// Cells of a grid, 1 = taken.
struct Grid
{
    int               w = 0, h = 0;
    std::vector<char> c;
    char &at(int x, int y) { return c[size_t(y) * w + x]; }
    char  at(int x, int y) const { return c[size_t(y) * w + x]; }
};

// Even-odd fill of the rings, cell centres; origin is the centre of cell (0, 0) minus half a cell.
void fill(Grid &g, const std::vector<Ring> &rings, P origin, double res)
{
    std::vector<double> xs;
    for (int y = 0; y < g.h; ++y) {
        const double cy = origin.y + (y + 0.5) * res;
        xs.clear();
        for (const Ring &r : rings)
            for (size_t i = 0; i < r.size(); ++i) {
                const P &a = r[i], &b = r[(i + 1) % r.size()];
                if ((a.y <= cy) != (b.y <= cy))
                    xs.push_back(a.x + (cy - a.y) * (b.x - a.x) / (b.y - a.y));
            }
        std::sort(xs.begin(), xs.end());
        for (size_t k = 0; k + 1 < xs.size(); k += 2) {
            const int x0 = std::max(0, int(std::ceil((xs[k] - origin.x) / res - 0.5)));
            const int x1 = std::min(g.w - 1, int(std::floor((xs[k + 1] - origin.x) / res - 0.5)));
            for (int x = x0; x <= x1; ++x)
                g.at(x, y) = 1;
        }
    }
}

// Grows the taken cells by a disc of radius r cells.
Grid dilate(const Grid &g, int r)
{
    if (r <= 0)
        return g;
    Grid out = g;
    std::vector<int> half(2 * r + 1);
    for (int dy = -r; dy <= r; ++dy)
        half[dy + r] = int(std::floor(std::sqrt(double(r * r - dy * dy))));
    std::vector<int> pre(g.w + 1);
    for (int y = 0; y < g.h; ++y) {
        pre[0] = 0;
        for (int x = 0; x < g.w; ++x)
            pre[x + 1] = pre[x] + g.at(x, y);
        if (pre[g.w] == 0)
            continue;
        for (int dy = -r; dy <= r; ++dy) {
            const int ty = y + dy;
            if (ty < 0 || ty >= g.h)
                continue;
            const int hw = half[dy + r];
            for (int x = 0; x < g.w; ++x)
                if (!out.at(x, ty) && pre[std::min(g.w, x + hw + 1)] - pre[std::max(0, x - hw)] > 0)
                    out.at(x, ty) = 1;
        }
    }
    return out;
}

// Rows of 64 cells.
struct Bits
{
    int                   w = 0, h = 0, words = 0;
    std::vector<uint64_t> b;
    void init(int w_, int h_)
    {
        w = w_, h = h_, words = (w + 63) / 64 + 1;
        b.assign(size_t(h) * words, 0);
    }
    uint64_t *row(int y) { return &b[size_t(y) * words]; }
    const uint64_t *row(int y) const { return &b[size_t(y) * words]; }
    void set(int x, int y) { row(y)[x >> 6] |= uint64_t(1) << (x & 63); }
};

// An item at one turn: its taken cells grown by half the spacing, shifted to every bit offset.
struct Shape
{
    double             angle = 0.;
    int                w = 0, h = 0, pad = 0;
    P                  qmin{};    // corner of the turned silhouette, item centre at 0
    int                fx0 = 0, fy0 = 0, fx1 = 0, fy1 = 0; // the silhouette's own cells (no spacing)
    std::vector<Bits>  shifted;   // [bit offset]
    std::vector<int>   rows;      // rows with cells
    Grid               grown;
};

Shape make_shape(const Item &it, P centre, double angle, double res, int pad)
{
    Shape s;
    s.angle = angle;
    s.pad   = pad;
    const double ca = std::cos(angle), sa = std::sin(angle);
    std::vector<Ring> turned;
    P lo{1e300, 1e300}, hi{-1e300, -1e300};
    for (const Ring &r : it.rings) {
        Ring t;
        for (const P &p : r) {
            const double x = p.x - centre.x, y = p.y - centre.y;
            const P      q{ca * x - sa * y, sa * x + ca * y};
            lo = {std::min(lo.x, q.x), std::min(lo.y, q.y)};
            hi = {std::max(hi.x, q.x), std::max(hi.y, q.y)};
            t.push_back(q);
        }
        turned.push_back(std::move(t));
    }
    s.qmin = lo;
    Grid g;
    g.w = int(std::ceil((hi.x - lo.x) / res)) + 1 + 2 * pad;
    g.h = int(std::ceil((hi.y - lo.y) / res)) + 1 + 2 * pad;
    g.c.assign(size_t(g.w) * g.h, 0);
    fill(g, turned, {lo.x - pad * res, lo.y - pad * res}, res);
    s.fx0 = g.w, s.fy0 = g.h, s.fx1 = -1, s.fy1 = -1;
    for (int y = 0; y < g.h; ++y)
        for (int x = 0; x < g.w; ++x)
            if (g.at(x, y)) {
                s.fx0 = std::min(s.fx0, x), s.fx1 = std::max(s.fx1, x);
                s.fy0 = std::min(s.fy0, y), s.fy1 = std::max(s.fy1, y);
            }
    s.grown = dilate(g, pad);
    s.w     = g.w;
    s.h     = g.h;
    s.shifted.resize(64);
    for (int k = 0; k < 64; ++k) {
        Bits &b = s.shifted[k];
        b.init(g.w + k, g.h);
        for (int y = 0; y < g.h; ++y)
            for (int x = 0; x < g.w; ++x)
                if (s.grown.at(x, y))
                    b.set(x + k, y);
    }
    for (int y = 0; y < g.h; ++y)
        for (int x = 0; x < g.w; ++x)
            if (s.grown.at(x, y)) {
                s.rows.push_back(y);
                break;
            }
    return s;
}

bool collides(const Bits &bed, const Shape &s, int X, int Y)
{
    const Bits &b  = s.shifted[X & 63];
    const int   w0 = X >> 6;
    for (int y : s.rows) {
        const uint64_t *br = bed.row(Y + y);
        const uint64_t *ir = b.row(y);
        for (int k = 0; k < b.words && w0 + k < bed.words; ++k)
            if (br[w0 + k] & ir[k])
                return true;
    }
    return false;
}

void place(Bits &bed, const Shape &s, int X, int Y)
{
    for (int y = 0; y < s.h; ++y)
        for (int x = 0; x < s.w; ++x)
            if (s.grown.at(x, y))
                bed.set(X + x, Y + y);
}

double ring_area(const Ring &r)
{
    double a = 0.;
    for (size_t i = 0; i < r.size(); ++i) {
        const P &p = r[i], &q = r[(i + 1) % r.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return 0.5 * a;
}

} // namespace

int cli(const char *in_path, const char *out_path)
{
    std::ifstream in(in_path);
    std::string   line, tag;
    int           version = 0;
    if (!std::getline(in, line) || (std::istringstream(line) >> tag >> version, tag != "revo-arrange-request" || version != 1)) {
        std::cerr << "RevoEngine: not an arrange request\n";
        return 1;
    }
    Ring              bed;
    double            spacing = 6.;
    bool              rotate  = false;
    std::vector<Item> items;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        ls >> tag;
        if (tag == "bed" || tag == "ring") {
            Ring r;
            P    p;
            while (ls >> p.x >> p.y)
                r.push_back(p);
            if (tag == "bed")
                bed = r;
            else if (!items.empty() && r.size() >= 3)
                items.back().rings.push_back(r);
        } else if (tag == "spacing")
            ls >> spacing;
        else if (tag == "rotate") {
            int v = 0;
            ls >> v;
            rotate = v != 0;
        } else if (tag == "item") {
            items.push_back({});
            ls >> items.back().id;
        }
    }
    if (bed.size() < 3) {
        std::cerr << "RevoEngine: arrange request without a bed\n";
        return 1;
    }

    P blo{1e300, 1e300}, bhi{-1e300, -1e300};
    for (const P &p : bed)
        blo = {std::min(blo.x, p.x), std::min(blo.y, p.y)}, bhi = {std::max(bhi.x, p.x), std::max(bhi.y, p.y)};
    const double res  = std::max(0.5, std::max(bhi.x - blo.x, bhi.y - blo.y) / 500.);
    const int    pad  = std::max(0, int(std::lround(0.5 * spacing / res)));
    // The grid reaches half the spacing past the bed: a part's spacing may hang over the edge, the part may not.
    const P      gmin{blo.x - pad * res, blo.y - pad * res};
    Grid         free_bed;
    free_bed.w = int(std::ceil((bhi.x - blo.x) / res)) + 2 * pad;
    free_bed.h = int(std::ceil((bhi.y - blo.y) / res)) + 2 * pad;
    free_bed.c.assign(size_t(free_bed.w) * free_bed.h, 0);
    fill(free_bed, {bed}, gmin, res);
    free_bed = dilate(free_bed, pad);
    Bits grid;
    grid.init(free_bed.w, free_bed.h);
    for (int y = 0; y < free_bed.h; ++y)
        for (int x = 0; x < grid.words * 64; ++x)
            if (x >= free_bed.w || !free_bed.at(x, y))
                grid.row(y)[x >> 6] |= uint64_t(1) << (x & 63);

    for (Item &it : items) {
        // Largest outline first: a frame goes in before the parts that may fit inside it.
        for (const Ring &r : it.rings)
            it.area = std::max(it.area, std::abs(ring_area(r)));
    }
    std::vector<size_t> order(items.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return items[a].area > items[b].area; });

    struct Placed
    {
        bool   ok = false;
        double angle = 0., tx = 0., ty = 0.;
        int    x0, y0, x1, y1; // the part's own cells on the grid
    };
    std::vector<Placed> placed(items.size());
    int bx0 = 1 << 30, by0 = 1 << 30, bx1 = -1, by1 = -1; // box around the parts placed so far
    const int turns = rotate ? 24 : 1;
    for (size_t idx : order) {
        const Item &it = items[idx];
        if (it.rings.empty())
            continue;
        P lo{1e300, 1e300}, hi{-1e300, -1e300};
        for (const Ring &r : it.rings)
          for (const P &p : r)
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)}, hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
        const P centre{0.5 * (lo.x + hi.x), 0.5 * (lo.y + hi.y)};
        double  best = 1e300;
        Shape   best_s;
        int     best_x = 0, best_y = 0;
        for (int t = 0; t < turns; ++t) {
            Shape s = make_shape(it, centre, t * 2. * 3.14159265358979323846 / turns, res, pad);
            for (int Y = 0; Y + s.h <= grid.h; ++Y)
                for (int X = 0; X + s.w <= free_bed.w; ++X) {
                    const int    x0 = X + s.fx0, y0 = Y + s.fy0, x1 = X + s.fx1, y1 = Y + s.fy1;
                    const double box = bx1 < 0 ? 0. :
                                                 double(std::max(bx1, x1) - std::min(bx0, x0) + 1) *
                                                     double(std::max(by1, y1) - std::min(by0, y0) + 1);
                    // At equal box, square turns win: they keep the part's edges along the axes.
                    const double score = box + (turns > 1 && t % (turns / 4) != 0 ? 0.5 : 0.) + 1e-6 * (double(Y) * grid.w + X);
                    if (score >= best || collides(grid, s, X, Y))
                        continue;
                    best = score, best_x = X, best_y = Y;
                    best_s = s;
                }
        }
        if (best >= 1e299)
            continue;
        place(grid, best_s, best_x, best_y);
        Placed &pl = placed[idx];
        pl.ok      = true;
        pl.angle   = best_s.angle;
        const double ca = std::cos(pl.angle), sa = std::sin(pl.angle);
        // Item cell (i, j) lies at qmin + (i - pad + 1/2) res in the turned frame, grid cell X + i at gmin + (X + i + 1/2) res.
        pl.tx = -(ca * centre.x - sa * centre.y) + gmin.x + (best_x + pad) * res - best_s.qmin.x;
        pl.ty = -(sa * centre.x + ca * centre.y) + gmin.y + (best_y + pad) * res - best_s.qmin.y;
        pl.x0 = best_x + best_s.fx0, pl.y0 = best_y + best_s.fy0, pl.x1 = best_x + best_s.fx1, pl.y1 = best_y + best_s.fy1;
        bx0 = std::min(bx0, pl.x0), by0 = std::min(by0, pl.y0), bx1 = std::max(bx1, pl.x1), by1 = std::max(by1, pl.y1);
    }

    // Centre the layout on the bed, by whole cells, when it stays inside the bed's box.
    if (bx1 >= 0) {
        const int bedx0 = pad, bedy0 = pad, bedx1 = free_bed.w - 1 - pad, bedy1 = free_bed.h - 1 - pad;
        const int dx = ((bedx0 + bedx1) - (bx0 + bx1)) / 2, dy = ((bedy0 + bedy1) - (by0 + by1)) / 2;
        bool rect = true;
        for (const P &p : bed)
            rect &= (std::abs(p.x - blo.x) < 1e-6 || std::abs(p.x - bhi.x) < 1e-6) &&
                    (std::abs(p.y - blo.y) < 1e-6 || std::abs(p.y - bhi.y) < 1e-6);
        if (rect && bx0 + dx >= bedx0 && bx1 + dx <= bedx1 && by0 + dy >= bedy0 && by1 + dy <= bedy1)
            for (Placed &pl : placed)
                if (pl.ok)
                    pl.tx += dx * res, pl.ty += dy * res;
    }

    std::ofstream out(out_path);
    char          buf[160];
    for (size_t i = 0; i < items.size(); ++i) {
        if (placed[i].ok)
            std::snprintf(buf, sizeof(buf), "%s %.4f %.4f %.6f\n", items[i].id.c_str(), placed[i].tx, placed[i].ty,
                          placed[i].angle);
        else
            std::snprintf(buf, sizeof(buf), "%s -\n", items[i].id.c_str());
        out << buf;
    }
    return out ? 0 : 1;
}

} // namespace arrange
} // namespace revo
