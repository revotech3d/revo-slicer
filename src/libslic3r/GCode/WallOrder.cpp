#include "WallOrder.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

namespace Slic3r {
namespace WallOrder {

static double dist(const Point &a, const Point &b) { return (a - b).cast<double>().norm(); }

static bool holds(const BoundingBox &outer, const BoundingBox &inner)
{
    return outer.min.x() <= inner.min.x() && outer.min.y() <= inner.min.y() && outer.max.x() >= inner.max.x() &&
           outer.max.y() >= inner.max.y();
}

std::vector<std::vector<size_t>> group_concentric(const std::vector<BoundingBox> &boxes, coord_t max_gap)
{
    const size_t        n = boxes.size();
    std::vector<size_t> parent(n);
    for (size_t i = 0; i < n; ++i)
        parent[i] = i;
    auto root = [&parent](size_t i) {
        while (parent[i] != i)
            i = parent[i] = parent[parent[i]];
        return i;
    };
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j) {
            const BoundingBox &a = boxes[i];
            const BoundingBox &b = boxes[j];
            if (!a.defined || !b.defined)
                continue;
            const coord_t gap = std::max({std::abs(a.min.x() - b.min.x()), std::abs(a.min.y() - b.min.y()),
                                          std::abs(a.max.x() - b.max.x()), std::abs(a.max.y() - b.max.y())});
            if (gap <= max_gap && (holds(a, b) || holds(b, a)))
                parent[root(j)] = root(i);
        }
    // Groups in the order of their first wall, walls inside a group in generation order.
    std::vector<std::vector<size_t>> groups;
    std::vector<size_t>              group_of(n, size_t(-1));
    for (size_t i = 0; i < n; ++i) {
        size_t &g = group_of[root(i)];
        if (g == size_t(-1)) {
            g = groups.size();
            groups.emplace_back();
        }
        groups[g].push_back(i);
    }
    return groups;
}

double Cost::operator()(const Point &a, const Point &b) const
{
    const double d = dist(a, b);
    return d + (d > retract_min ? retract_penalty : 0.) + (d > lift_min ? lift_penalty : 0.);
}

Point entry_from(const Unit &unit, const Point &from)
{
    if (unit.reversible)
        return dist(from, unit.exit) < dist(from, unit.entry) ? unit.exit : unit.entry;
    if (unit.ring.empty())
        return unit.entry;
    const Point *best = &unit.ring.front();
    double       best_d = std::numeric_limits<double>::max();
    for (const Point &p : unit.ring) {
        const double d = (p - from).cast<double>().squaredNorm();
        if (d < best_d) {
            best_d = d;
            best   = &p;
        }
    }
    return *best;
}

Point exit_from(const Unit &unit, const Point &entry)
{
    if (unit.reversible)
        return entry == unit.entry ? unit.exit : unit.entry;
    return unit.ring.empty() ? unit.exit : entry;
}

double travel_length(const std::vector<Unit> &units, const std::vector<size_t> &order, const Point &start, const Cost &cost)
{
    double len = 0.;
    Point  pos = start;
    for (size_t i : order) {
        const Point in = entry_from(units[i], pos);
        len += cost(pos, in);
        pos = exit_from(units[i], in);
    }
    return len;
}

std::vector<size_t> order_units(const std::vector<Unit> &units_in, const Point &start, const Cost &cost,
                                std::vector<Point> *entries)
{
    // Free seams and directions are resolved along the greedy chain, then held fixed while Or-opt moves the units.
    std::vector<Unit>   units = units_in;
    const size_t        n     = units.size();
    std::vector<size_t> order;
    order.reserve(n);
    if (n == 0)
        return order;

    // Greedy chain: always the nearest unit next. The units are put in a grid by every point they can be entered at,
    // and the search walks rings of cells outwards from the nozzle until no unentered cell can hold a nearer unit,
    // so a layer with thousands of holes is not scanned whole for every step.
    std::vector<bool> used(n, false);
    Point             lo = start, hi = start;
    auto              each_point = [&](size_t i, auto &&f) {
        f(units[i].entry);
        if (units[i].reversible)
            f(units[i].exit);
        for (const Point &p : units[i].ring)
            f(p);
    };
    for (size_t i = 0; i < n; ++i)
        each_point(i, [&](const Point &p) { lo = lo.cwiseMin(p); hi = hi.cwiseMax(p); });
    const double span = std::max(1., std::max(double(hi.x() - lo.x()), double(hi.y() - lo.y())));
    const int    side = std::max(1, std::min(512, int(std::sqrt(double(n)))));
    const double cell = span / side + 1.;
    auto         key  = [&](const Point &p) {
        return std::make_pair(std::clamp(int((p.x() - lo.x()) / cell), 0, side - 1),
                              std::clamp(int((p.y() - lo.y()) / cell), 0, side - 1));
    };
    std::vector<std::vector<size_t>> grid(size_t(side) * side);
    for (size_t i = 0; i < n; ++i)
        each_point(i, [&](const Point &p) {
            const auto c = key(p);
            std::vector<size_t> &b = grid[size_t(c.second) * side + c.first];
            if (b.empty() || b.back() != i)
                b.push_back(i);
        });

    Point pos = start;
    for (size_t step = 0; step < n; ++step) {
        size_t     best      = n;
        double     best_dist = std::numeric_limits<double>::max();
        const auto c0        = key(pos);
        for (int r = 0; r < side; ++r) {
            // Every cell outside ring r - 1 is at least (r - 1) cells away from the nozzle's cell.
            if (best < n && best_dist <= (r - 1) * cell)
                break;
            for (int cy = c0.second - r; cy <= c0.second + r; ++cy)
                for (int cx = c0.first - r; cx <= c0.first + r; ++cx) {
                    if (cx < 0 || cy < 0 || cx >= side || cy >= side ||
                        (std::abs(cx - c0.first) != r && std::abs(cy - c0.second) != r))
                        continue;
                    for (size_t i : grid[size_t(cy) * side + cx]) {
                        if (used[i])
                            continue;
                        const double d = dist(pos, entry_from(units[i], pos));
                        if (d < best_dist || (d == best_dist && i < best)) {
                            best_dist = d;
                            best      = i;
                        }
                    }
                }
        }
        used[best] = true;
        order.push_back(best);
        units[best].entry      = entry_from(units[best], pos);
        units[best].exit       = exit_from(units[best], units[best].entry);
        units[best].ring.clear();
        units[best].reversible = false;
        pos = units[best].exit;
    }

    if (n >= 3) {
        // Or-opt: move a run of 1 to 3 units between two other units when that lowers the cost. Every change is
        // measured by the three travels it removes and the three it adds. The edge into position k is the travel
        // from the exit of the unit before it (or from the start).
        auto from = [&](const std::vector<size_t> &o, size_t k) { return k == 0 ? start : units[o[k - 1]].exit; };
        auto edge = [&](const std::vector<size_t> &o, size_t k) { return k < o.size() ? cost(from(o, k), units[o[k]].entry) : 0.; };

        const size_t window   = 60; // how far a run may move; units far apart in the chain are far apart in space
        const size_t max_pass = 20;
        for (size_t pass = 0; pass < max_pass; ++pass) {
            bool improved = false;
            for (size_t seg = 1; seg <= 3; ++seg)
                for (size_t i = 0; i + seg <= n; ++i) {
                    const size_t j = i + seg; // the run is order[i, j)
                    const Point  before = from(order, i);
                    const double out    = cost(before, units[order[i]].entry) + edge(order, j) -
                                       (j < n ? cost(before, units[order[j]].entry) : 0.);
                    double best_gain = 1e-6;
                    size_t best_k    = n + 1;
                    // Insert the run before order[k] (k == n: at the end), measured in the sequence without the run.
                    const size_t k_lo = i > window ? i - window : 0;
                    const size_t k_hi = std::min(n, j + window);
                    for (size_t k = k_lo; k <= k_hi; ++k) {
                        if (k >= i && k <= j)
                            continue;
                        const Point  a       = k == 0 ? start : (k == j ? before : units[order[k - 1]].exit);
                        const double removed = k < n ? cost(a, units[order[k]].entry) : 0.;
                        const double added   = cost(a, units[order[i]].entry) +
                                             (k < n ? cost(units[order[j - 1]].exit, units[order[k]].entry) : 0.);
                        const double gain = out - (added - removed);
                        if (gain > best_gain) {
                            best_gain = gain;
                            best_k    = k;
                        }
                    }
                    if (best_k <= n) {
                        std::vector<size_t> run(order.begin() + i, order.begin() + j);
                        std::vector<size_t> next;
                        next.reserve(n);
                        for (size_t k = 0; k <= n; ++k) {
                            if (k == best_k)
                                next.insert(next.end(), run.begin(), run.end());
                            if (k < n && (k < i || k >= j))
                                next.push_back(order[k]);
                        }
                        order.swap(next);
                        improved = true;
                    }
                }
            // A reversible unit may also be turned around where it stands.
            for (size_t i = 0; i < n; ++i) {
                Unit &u = units[order[i]];
                if (!units_in[order[i]].reversible)
                    continue;
                const Point  a    = from(order, i);
                const double now  = cost(a, u.entry) + (i + 1 < n ? cost(u.exit, units[order[i + 1]].entry) : 0.);
                const double flip = cost(a, u.exit) + (i + 1 < n ? cost(u.entry, units[order[i + 1]].entry) : 0.);
                if (flip + 1e-6 < now) {
                    std::swap(u.entry, u.exit);
                    improved = true;
                }
            }
            // 2-opt over runs of paths that may be printed either way round: the run is printed backwards, every
            // path in it turned around, when that joins it better to its neighbours.
            for (size_t i = 0; i + 1 < n; ++i) {
                if (!units_in[order[i]].reversible)
                    continue;
                const Point a = from(order, i);
                for (size_t j = i + 1; j < std::min(n, i + window); ++j) {
                    if (!units_in[order[j]].reversible)
                        break;
                    const Unit  &ui   = units[order[i]];
                    const Unit  &uj   = units[order[j]];
                    const double next = j + 1 < n ? 1. : 0.;
                    const double now  = cost(a, ui.entry) + (next > 0. ? cost(uj.exit, units[order[j + 1]].entry) : 0.);
                    const double flip = cost(a, uj.exit) + (next > 0. ? cost(ui.entry, units[order[j + 1]].entry) : 0.);
                    if (flip + 1e-6 < now) {
                        std::reverse(order.begin() + i, order.begin() + j + 1);
                        for (size_t k = i; k <= j; ++k)
                            std::swap(units[order[k]].entry, units[order[k]].exit);
                        improved = true;
                        break;
                    }
                }
            }
            if (!improved)
                break;
        }
    }
    if (entries) {
        entries->clear();
        for (size_t i : order)
            entries->push_back(units[i].entry);
    }
    return order;
}

} // namespace WallOrder
} // namespace Slic3r
