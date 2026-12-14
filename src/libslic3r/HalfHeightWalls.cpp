#include "HalfHeightWalls.hpp"

#include <algorithm>
#include <memory>
#include <vector>

#include "AABBTreeLines.hpp"
#include "ExtrusionEntity.hpp"
#include "ExtrusionEntityCollection.hpp"
#include "libslic3r.h"

namespace Slic3r {

namespace {

// The paths of a wall: a loop (classic walls), a multi-path or a single path (Arachne walls).
std::vector<ExtrusionPath *> wall_paths(ExtrusionEntity *entity)
{
    std::vector<ExtrusionPath *> out;
    if (dynamic_cast<ExtrusionLoopSloped *>(entity) != nullptr)
        return out;
    if (auto *loop = dynamic_cast<ExtrusionLoop *>(entity))
        for (ExtrusionPath &path : loop->paths)
            out.push_back(&path);
    else if (auto *multi = dynamic_cast<ExtrusionMultiPath *>(entity))
        for (ExtrusionPath &path : multi->paths)
            out.push_back(&path);
    else if (auto *path = dynamic_cast<ExtrusionPath *>(entity))
        out.push_back(path);
    return out;
}

bool is_outer_wall(const std::vector<ExtrusionPath *> &paths)
{
    bool outer = false;
    for (const ExtrusionPath *path : paths) {
        if (path->z_contoured)
            return false;
        outer |= path->role() == erExternalPerimeter;
    }
    return outer;
}

void collect(const ExtrusionEntityCollection &collection, Lines &out)
{
    for (const ExtrusionEntity *entity : collection.entities)
        if (auto *child = dynamic_cast<const ExtrusionEntityCollection *>(entity))
            collect(*child, out);
        else if (const std::vector<ExtrusionPath *> paths = wall_paths(const_cast<ExtrusionEntity *>(entity)); is_outer_wall(paths))
            for (const ExtrusionPath *path : paths)
                for (size_t i = 0; i + 1 < path->polyline.points.size(); ++i) {
                    const Point3 &a = path->polyline.points[i], &b = path->polyline.points[i + 1];
                    out.emplace_back(Point(a.x(), a.y()), Point(b.x(), b.y()));
                }
}

struct Shifter
{
    std::unique_ptr<AABBTreeLines::LinesDistancer<Line>> below, above;
    double                                               h;

    // Quarter of the way from p towards the nearest point of `lines`, if it is closer than `reach`.
    static Point toward(const AABBTreeLines::LinesDistancer<Line> *lines, const Point &p, double reach)
    {
        if (!lines)
            return p;
        const auto [dist, idx, q] = lines->distance_from_lines_extra<false>(p);
        if (idx == size_t(-1) || dist > reach)
            return p;
        return Point(coord_t(p.x() + 0.25 * (q.x() - p.x())), coord_t(p.y() + 0.25 * (q.y() - p.y())));
    }

    void apply(ExtrusionEntityCollection &collection) const
    {
        std::vector<ExtrusionEntity *> out;
        out.reserve(collection.entities.size());
        for (ExtrusionEntity *entity : collection.entities) {
            if (auto *child = dynamic_cast<ExtrusionEntityCollection *>(entity)) {
                this->apply(*child);
                out.push_back(entity);
                continue;
            }
            const std::vector<ExtrusionPath *> upper = wall_paths(entity);
            if (!is_outer_wall(upper)) {
                out.push_back(entity);
                continue;
            }
            // Where each point goes: lower and upper half bead.
            std::vector<std::vector<std::pair<Point, Point>>> moves(upper.size());
            coord_t                                           moved = 0;
            for (size_t ip = 0; ip < upper.size(); ++ip) {
                const double reach = scale_(upper[ip]->width);
                for (const Point3 &p3 : upper[ip]->polyline.points) {
                    const Point p(p3.x(), p3.y());
                    const Point lo = toward(below.get(), p, reach), up = toward(above.get(), p, reach);
                    moved = std::max({moved, (lo - p).cwiseAbs().maxCoeff(), (up - p).cwiseAbs().maxCoeff()});
                    moves[ip].emplace_back(lo, up);
                }
            }
            if (moved < scale_(0.01)) {
                out.push_back(entity);
                continue;
            }
            ExtrusionEntity                   *lower_entity = entity->clone();
            const std::vector<ExtrusionPath *> lower        = wall_paths(lower_entity);
            for (size_t ip = 0; ip < upper.size(); ++ip)
                for (size_t i = 0; i < upper[ip]->polyline.points.size(); ++i) {
                    const auto &[lo, up]          = moves[ip][i];
                    Point3     &p3                = upper[ip]->polyline.points[i];
                    lower[ip]->polyline.points[i] = Point3(lo.x(), lo.y(), coord_t(scale_(-0.5 * h)));
                    p3                            = Point3(up.x(), up.y(), p3.z());
                }
            for (ExtrusionPath *path : lower)
                path->z_contoured = true;
            for (ExtrusionPath *path : upper)
                path->mm3_per_mm *= 0.5;
            // Lower wall first, and kept together: the upper one stands on it.
            auto *pair    = new ExtrusionEntityCollection();
            pair->no_sort = true;
            pair->entities.push_back(lower_entity);
            pair->entities.push_back(entity);
            out.push_back(pair);
        }
        collection.entities = std::move(out);
    }
};

} // namespace

Lines external_wall_lines(const ExtrusionEntityCollection &perimeters)
{
    Lines lines;
    collect(perimeters, lines);
    return lines;
}

void apply_half_height_walls(ExtrusionEntityCollection &perimeters, const Lines &below, const Lines &above, double layer_height)
{
    if (layer_height <= 0.)
        return;
    Shifter shifter;
    shifter.h = layer_height;
    if (!below.empty())
        shifter.below = std::make_unique<AABBTreeLines::LinesDistancer<Line>>(below);
    if (!above.empty())
        shifter.above = std::make_unique<AABBTreeLines::LinesDistancer<Line>>(above);
    shifter.apply(perimeters);
}

} // namespace Slic3r
