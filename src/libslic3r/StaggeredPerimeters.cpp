#include "StaggeredPerimeters.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "ExtrusionEntity.hpp"
#include "ExtrusionEntityCollection.hpp"
#include "libslic3r.h"

namespace Slic3r {

namespace {

// Raises (dz > 0) the path and scales its flow so the extruded volume is `flow` times the normal one.
void stagger_path(ExtrusionPath &path, double dz, double flow)
{
    if (dz > 0.) {
        const coord_t z = coord_t(scale_(dz));
        for (Point3 &p : path.polyline.points)
            p.z() = z;
        path.z_contoured = true;
        // The generator multiplies the flow of a contoured path by (h + dz) / h.
        if (path.height > 0.f)
            flow *= path.height / (path.height + dz);
    }
    path.mm3_per_mm *= flow;
}

bool is_odd_wall(const ExtrusionEntity &entity) { return entity.inset_idx > 0 && entity.inset_idx % 2 == 1; }

void stagger_entity(ExtrusionEntity &entity, double dz, double flow)
{
    if (auto *loop = dynamic_cast<ExtrusionLoop *>(&entity)) {
        for (ExtrusionPath &path : loop->paths)
            stagger_path(path, dz, flow);
    } else if (auto *multi = dynamic_cast<ExtrusionMultiPath *>(&entity)) {
        for (ExtrusionPath &path : multi->paths)
            stagger_path(path, dz, flow);
    } else if (auto *path = dynamic_cast<ExtrusionPath *>(&entity)) {
        stagger_path(*path, dz, flow);
    }
}

void scale_inner_walls(ExtrusionEntityCollection &collection, double flow)
{
    for (ExtrusionEntity *entity : collection.entities) {
        if (auto *child = dynamic_cast<ExtrusionEntityCollection *>(entity))
            scale_inner_walls(*child, flow);
        else if (entity->inset_idx > 0)
            stagger_entity(*entity, 0., flow);
    }
}

void stagger_collection(ExtrusionEntityCollection &collection, double dz, double flow)
{
    bool any_odd = false;
    for (ExtrusionEntity *entity : collection.entities) {
        if (auto *child = dynamic_cast<ExtrusionEntityCollection *>(entity))
            stagger_collection(*child, dz, flow);
        else if (is_odd_wall(*entity)) {
            stagger_entity(*entity, dz, flow);
            any_odd = true;
        }
    }
    // Print the raised walls after the flat ones of the same group.
    if (any_odd && dz > 0.)
        std::stable_partition(collection.entities.begin(), collection.entities.end(),
                              [](const ExtrusionEntity *e) { return !is_odd_wall(*e); });
}

} // namespace

void apply_staggered_perimeters(ExtrusionEntityCollection &perimeters, size_t layer_idx, size_t layer_count, double layer_height)
{
    if (layer_idx == 0 || layer_count < 3 || layer_height <= 0.)
        return;
    const bool last = layer_idx + 1 == layer_count;
    const double dz   = last ? 0. : 0.5 * layer_height;
    const double flow = layer_idx == 1 ? 1.5 : last ? 0.5 : 1.;
    stagger_collection(perimeters, dz, flow);
}

void apply_interlocking_flow(ExtrusionEntityCollection &perimeters, double flow)
{
    if (flow > 0. && std::abs(flow - 1.) > 1e-6)
        scale_inner_walls(perimeters, flow);
}

} // namespace Slic3r
