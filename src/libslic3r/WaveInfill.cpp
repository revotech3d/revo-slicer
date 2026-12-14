#include "WaveInfill.hpp"

#include <cmath>
#include <memory>
#include <vector>

#include "BoundingBox.hpp"
#include "ExtrusionEntity.hpp"
#include "ExtrusionEntityCollection.hpp"
#include "libslic3r.h"

namespace Slic3r {

double wave_infill_dz(double x, double y, double amplitude, double wavelength)
{
    const double w = 2. * PI / wavelength;
    return amplitude * 0.5 * (1. - std::cos(w * x) * std::cos(w * y));
}

namespace {

struct Wave
{
    bool              raise;
    ExtrusionRole     role;
    const ExPolygons &area;
    BoundingBoxes     bboxes;
    double            h, amplitude, wavelength, max_segment;

    double dz_at(const Point &p) const
    {
        for (size_t i = 0; i < area.size(); ++i)
            if (bboxes[i].contains(p) && area[i].contains(p))
                return wave_infill_dz(unscale<double>(p.x()), unscale<double>(p.y()), amplitude, wavelength);
        return 0.;
    }

    // The path cut into pieces; raised pieces carry their z, flat pieces their own flow.
    ExtrusionMultiPath split(const ExtrusionPath &path) const
    {
        ExtrusionMultiPath out;
        out.inset_idx = path.inset_idx;
        const Points3 &pts = path.polyline.points;
        if (raise) {
            ExtrusionPath p = path;
            p.polyline.points.clear();
            for (size_t i = 0; i + 1 < pts.size(); ++i) {
                const Vec2d a = unscale(Point(pts[i].x(), pts[i].y())), b = unscale(Point(pts[i + 1].x(), pts[i + 1].y()));
                const int   n = std::max(1, int(std::ceil((b - a).norm() / max_segment)));
                for (int s = (i == 0 ? 0 : 1); s <= n; ++s) {
                    const Point q = Point::new_scale(a + (b - a) * (double(s) / n));
                    p.polyline.points.emplace_back(q.x(), q.y(), coord_t(scale_(dz_at(q))));
                }
            }
            p.z_contoured = true;
            out.paths.push_back(std::move(p));
            return out;
        }
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const Vec2d a = unscale(Point(pts[i].x(), pts[i].y())), b = unscale(Point(pts[i + 1].x(), pts[i + 1].y()));
            const int   n = std::max(1, int(std::ceil((b - a).norm() / max_segment)));
            for (int s = 0; s < n; ++s) {
                const Vec2d   p0 = a + (b - a) * (double(s) / n), p1 = a + (b - a) * (double(s + 1) / n);
                ExtrusionPath piece = path;
                const Point   q0 = Point::new_scale(p0), q1 = Point::new_scale(p1);
                piece.polyline.points = {Point3(q0.x(), q0.y(), coord_t(0)), Point3(q1.x(), q1.y(), coord_t(0))};
                const double dz = dz_at(Point::new_scale(0.5 * (p0 + p1)));
                piece.mm3_per_mm *= std::max(0., (h - dz) / h);
                out.paths.push_back(std::move(piece));
            }
        }
        return out;
    }

    void apply(ExtrusionEntityCollection &collection) const
    {
        for (ExtrusionEntity *&entity : collection.entities) {
            if (auto *child = dynamic_cast<ExtrusionEntityCollection *>(entity)) {
                this->apply(*child);
            } else if (auto *path = dynamic_cast<ExtrusionPath *>(entity); path && path->role() == role && !path->z_contoured) {
                auto *multi = new ExtrusionMultiPath(this->split(*path));
                delete entity;
                entity = multi;
            } else if (auto *multi = dynamic_cast<ExtrusionMultiPath *>(entity); multi && !multi->paths.empty() &&
                       multi->paths.front().role() == role) {
                ExtrusionMultiPath out;
                out.inset_idx = multi->inset_idx;
                for (const ExtrusionPath &p : multi->paths)
                    if (p.z_contoured)
                        out.paths.push_back(p);
                    else
                        append(out.paths, this->split(p).paths);
                *multi = std::move(out);
            }
        }
    }
};

} // namespace

void apply_wave_infill(ExtrusionEntityCollection &fills, bool raise, const ExPolygons &area, double layer_height,
                       double amplitude, double wavelength, double max_segment, ExtrusionRole role)
{
    if (area.empty() || layer_height <= 0. || amplitude <= 0. || wavelength <= 0.)
        return;
    Wave wave{raise, role, area, {}, layer_height, amplitude, wavelength, max_segment};
    for (const ExPolygon &ex : area)
        wave.bboxes.emplace_back(get_extents(ex));
    wave.apply(fills);
}

} // namespace Slic3r
