#include "AutoSplit.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "BoundingBox.hpp"
#include "ClipperUtils.hpp"
#include "MeshBoolean.hpp"
#include "ExPolygon.hpp"
#include "TriangleMeshSlicer.hpp"

namespace Slic3r {

namespace {

// Rotation that brings `axis` onto +Z (the coordinate along it is kept), so every cut is a horizontal one.
Transform3d to_z(int axis)
{
    Transform3d t = Transform3d::Identity();
    if (axis == 0)
        t.linear() << 0., 0., -1., 0., 1., 0., 1., 0., 0.; // X -> Z
    else if (axis == 1)
        t.linear() << 1., 0., 0., 0., 0., -1., 0., 1., 0.; // Y -> Z
    return t;
}

struct Section
{
    size_t islands = 0, thin = 0;
};

Section section_at(const indexed_triangle_set &along_z, float z, double thin_area)
{
    Section s;
    const std::vector<ExPolygons> layers = slice_mesh_ex(along_z, {z});
    for (const ExPolygon &e : layers.front()) {
        ++s.islands;
        if (e.area() * SCALING_FACTOR * SCALING_FACTOR < thin_area) // area() is in scaled units
            ++s.thin;
    }
    return s;
}

} // namespace

AutoSplitPlan auto_split_plan(const indexed_triangle_set &mesh, const AutoSplitParams &p)
{
    AutoSplitPlan plan;
    if (mesh.indices.empty())
        return plan;
    for (int axis = 0; axis < 3; ++axis) {
        const Transform3d    t = to_z(axis);
        indexed_triangle_set m = mesh;
        its_transform(m, t);
        const BoundingBoxf3 bb = bounding_box(m);
        const double lo = bb.min.z(), extent = bb.max.z() - bb.min.z(), limit = p.limit[axis];
        if (extent <= limit || limit <= 0.)
            continue;
        const int n = int(std::ceil(extent / limit));
        std::vector<double> cuts;
        double prev = lo;
        for (int i = 1; i < n; ++i) {
            const double nominal = lo + extent * i / n;
            // Anywhere this part still fits and the rest still fits in the remaining parts.
            const double from    = std::max(prev + p.min_part, lo + extent - (n - i) * limit);
            const double to      = std::min(prev + limit, lo + extent - p.min_part);
            double best = std::clamp(nominal, from, to);
            if (to > from) {
                // Score every position, then judge each by its worst neighbour: a cut right at the edge of a thin
                // feature counts as cutting it.
                std::vector<std::pair<size_t, size_t>> score(p.candidates);
                for (int k = 0; k < p.candidates; ++k) {
                    const Section s = section_at(m, float(from + (to - from) * k / (p.candidates - 1)), p.thin_area);
                    score[k]        = {s.thin, s.islands};
                }
                std::pair<size_t, size_t> best_score{std::numeric_limits<size_t>::max(), 0};
                double best_off = 0.;
                for (int k = 0; k < p.candidates; ++k) {
                    auto worst = score[k];
                    if (k > 0) worst = std::max(worst, score[k - 1]);
                    if (k + 1 < p.candidates) worst = std::max(worst, score[k + 1]);
                    const double z   = from + (to - from) * k / (p.candidates - 1);
                    const double off = std::abs(z - nominal);
                    if (worst < best_score || (worst == best_score && off < best_off))
                        best_score = worst, best_off = off, best = z;
                }
            }
            cuts.push_back(best);
            prev = best;
        }
        plan.cuts[axis] = std::move(cuts);
    }
    return plan;
}

AutoSplitResult auto_split(const indexed_triangle_set &mesh, const AutoSplitPlan &plan, const AutoSplitJoints &joints)
{
    std::vector<indexed_triangle_set> pieces{mesh};
    for (int axis = 0; axis < 3; ++axis) {
        if (plan.cuts[axis].empty())
            continue;
        const Transform3d rot = to_z(axis); // world `axis` becomes +Z, so the cut positions hold as they are
        std::vector<indexed_triangle_set> next;
        for (indexed_triangle_set &piece : pieces) {
            its_transform(piece, rot);
            indexed_triangle_set rest = std::move(piece);
            for (double c : plan.cuts[axis]) {
                indexed_triangle_set upper, lower;
                cut_mesh(rest, float(c), &upper, &lower);
                if (!lower.indices.empty())
                    next.push_back(std::move(lower));
                rest = std::move(upper);
                if (rest.indices.empty())
                    break;
            }
            if (!rest.indices.empty())
                next.push_back(std::move(rest));
        }
        const Transform3d back = rot.inverse();
        for (indexed_triangle_set &piece : next)
            its_transform(piece, back);
        pieces = std::move(next);
    }
    AutoSplitResult res;
    res.parts = std::move(pieces);
    if (joints.type == SplitJoint::Glue)
        return res;

    const double r  = (joints.diameter + joints.clearance) / 2.;
    const double hd = joints.depth + joints.clearance; // hole depth on each side
    for (int axis = 0; axis < 3; ++axis) {
        const Transform3d    rot = to_z(axis), back = rot.inverse();
        indexed_triangle_set m   = mesh;
        its_transform(m, rot);
        for (double c : plan.cuts[axis]) {
            const std::vector<ExPolygons> layers = slice_mesh_ex(m, {float(c)});
            for (const ExPolygon &island : layers.front()) {
                ExPolygons room = offset_ex(island, -float(scale_(r + joints.wall)));
                std::vector<Vec3d> spots;
                for (const ExPolygon &e : room) {
                    // One joint near the middle of a small room; on a long one, two near its ends.
                    const BoundingBox bb = e.contour.bounding_box();
                    Point mid = e.contour.centroid();
                    if (!e.contains(mid))
                        mid = e.contour.points.front();
                    std::vector<Point> pts{mid};
                    if (joints.per_island > 1 && unscale<double>(bb.size().cast<double>().norm()) > 6. * r) {
                        const Points &cp = e.contour.points;
                        double best = 0.;
                        Point a = cp.front(), b = cp.front();
                        for (const Point &p : cp)
                            for (const Point &q : cp)
                                if (double d = (p - q).cast<double>().squaredNorm(); d > best)
                                    best = d, a = p, b = q;
                        // Pull the two ends a quarter of the way in, so they sit inside the room, not on its edge.
                        const Point pa = a + (mid - a) / 4, pb = b + (mid - b) / 4;
                        if (e.contains(pa) && e.contains(pb))
                            pts = {pa, pb};
                    }
                    for (const Point &pt : pts)
                        spots.emplace_back(unscale<double>(pt.x()), unscale<double>(pt.y()), c);
                }
                for (const Vec3d &spot : spots) {
                    // A joint must keep its wall from every other cut too, or the hole opens into another face.
                    const Vec3d world = back * spot;
                    bool        clear = true;
                    for (int o = 0; o < 3 && clear; ++o)
                        if (o != axis)
                            for (double oc : plan.cuts[o])
                                if (std::abs(world[o] - oc) < r + joints.wall)
                                    clear = false;
                    if (!clear)
                        continue;
                    indexed_triangle_set hole = its_make_cylinder(r, 2. * hd);
                    its_translate(hole, Vec3f(float(spot.x()), float(spot.y()), float(c - hd)));
                    its_transform(hole, back);
                    const BoundingBoxf3 hb = bounding_box(hole);
                    for (indexed_triangle_set &part : res.parts)
                        if (bounding_box(part).intersects(hb))
                            MeshBoolean::cgal::minus(part, hole);
                    if (joints.type == SplitJoint::Dowel) {
                        // The dowel is a little shorter than both holes, so the faces close fully.
                        res.dowels.push_back(its_make_cylinder(joints.diameter / 2., 2. * joints.depth - 0.4));
                    }
                    ++res.joints;
                }
            }
        }
    }
    return res;
}

} // namespace Slic3r
