#include "Perforation.hpp"

#include <algorithm>
#include <cmath>
#include <functional>

#include "BoundingBox.hpp"
#include "ExtrusionEntity.hpp"
#include "Polyline.hpp"

namespace Slic3r {

void perforate_extrusions(ExtrusionEntityCollection &coll, const ExPolygons &area, double dash, double gap, double phase)
{
    if (area.empty() || dash <= 0. || gap <= 0.)
        return;
    const BoundingBox abb    = get_extents(area);
    const double      period = dash + gap;
    const double      sample = std::min(0.2, 0.25 * std::min(dash, gap));
    auto inside = [&area, &abb](const Point &p) {
        if (! abb.contains(p))
            return false;
        for (const ExPolygon &ex : area)
            if (ex.contains(p))
                return true;
        return false;
    };
    // Cuts one path into the pieces to print: whole outside the area, dashes inside it.
    auto cut = [&](const ExtrusionPath &path, ExtrusionPaths &out) {
        const Points3 &pts = path.polyline.points;
        Points3        cur;
        double         along = 0.; // length printed inside the area so far, mm
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const Vec3d  a   = pts[i].cast<double>(), b = pts[i + 1].cast<double>();
            const double len = unscale<double>((b - a).head<2>().norm());
            const int    n   = std::max(1, int(std::ceil(len / sample)));
            if (cur.empty())
                cur.push_back(pts[i]);
            for (int s = 1; s <= n; ++s) {
                const Vec3d  p   = a + (b - a) * (double(s) / n);
                const Vec3d  mid = a + (b - a) * ((s - 0.5) / n);
                bool         print = true;
                if (inside(Point(coord_t(mid.x()), coord_t(mid.y())))) {
                    print = std::fmod(along + phase, period) < dash;
                    along += len / n;
                }
                const Point3 q(coord_t(p.x()), coord_t(p.y()), coord_t(p.z()));
                if (print) {
                    cur.push_back(q);
                } else {
                    if (cur.size() > 1) {
                        ExtrusionPath piece(path);
                        piece.polyline = Polyline3(cur);
                        out.emplace_back(std::move(piece));
                    }
                    cur.clear();
                    cur.push_back(q);
                }
            }
        }
        if (cur.size() > 1) {
            ExtrusionPath piece(path);
            piece.polyline = Polyline3(cur);
            out.emplace_back(std::move(piece));
        }
    };
    auto touches = [&abb](const ExtrusionEntity &e) { return get_extents(e.as_polyline()).overlap(abb); };
    // The pieces replace the entity in its own collection, as plain paths next to each other: the G-code
    // export takes paths, multi-paths and loops there, not a nested collection.
    std::function<void(ExtrusionEntityCollection &)> walk = [&](ExtrusionEntityCollection &coll) {
        ExtrusionEntitiesPtr result;
        result.reserve(coll.entities.size());
        for (ExtrusionEntity *e : coll.entities) {
            if (auto *c = dynamic_cast<ExtrusionEntityCollection *>(e)) {
                walk(*c);
                result.push_back(e);
                continue;
            }
            if (! touches(*e)) {
                result.push_back(e);
                continue;
            }
            const ExtrusionPaths *paths = nullptr;
            ExtrusionPaths        single;
            if (auto *p = dynamic_cast<ExtrusionPath *>(e))
                single.push_back(*p), paths = &single;
            else if (auto *mp = dynamic_cast<ExtrusionMultiPath *>(e))
                paths = &mp->paths;
            else if (auto *lp = dynamic_cast<ExtrusionLoop *>(e))
                paths = &lp->paths;
            if (paths == nullptr) {
                result.push_back(e);
                continue;
            }
            ExtrusionPaths pieces;
            for (const ExtrusionPath &path : *paths)
                cut(path, pieces);
            // Untouched when the area missed it: one piece with all the points.
            if (pieces.size() == paths->size()) {
                result.push_back(e);
                continue;
            }
            for (ExtrusionPath &piece : pieces)
                result.push_back(new ExtrusionPath(std::move(piece)));
            delete e;
        }
        coll.entities = std::move(result);
    };
    walk(coll);
}

} // namespace Slic3r
