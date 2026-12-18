#pragma once

#include <cmath>
#include <limits>
#include <memory>
#include <cstdint>
#include <string>
#include <vector>

#include "Point.hpp"
#include <admesh/stl.h>

namespace Slic3r {

// [r]evo non-planar layers.
//
// The object is flattened column by column before slicing and every G-code point is put back
// afterwards, so all layers above a flat base become curved surfaces and the last one follows the
// top of the model. Inside one column (x, y) the map is linear in z:
//
//   g(x, y)  top of the model seen from above, lowered where needed so that its slope stays within
//            the toolhead clearance angle (g <= top of the model)
//   k(x, y)  = (g - z_base) / (top - z_base), the thickness ratio of the layers in that column
//   flatten: z' = z_base + (z - z_base) / k      for z > z_base
//   curve:   z  = z_base + (z' - z_base) * k     for z' > z_base, extrusion scaled by k
//
// Layers up to z_base stay flat, so the first layers lie on the bed as usual. The flattened top is
// a whole number of layers above z_base, which makes the last layer follow g exactly.
//
// Conical mode (conical_angle != 0) replaces the column map by cones around the center of the object,
// so overhangs pointing outwards (positive angle) or inwards (negative angle) lean on the layer below:
//
//   s(x, y)  = -r(x, y) * tan(angle), r the distance from the center (from a ring of radius R0 around it:
//              r = | |p - c| - R0 |, so the layers fall away from the ring on both sides)
//   curve:   z  = z' + s * ramp(z'),   ramp = clamp((z' - z_base) / R, 0, 1), extrusion scaled by dz/dz'
//
// The ramp of height R lets the cones grow out of the flat base without going below it.
struct NonPlanarParams
{
    double max_angle_deg { 12.8 }; // steepest slope the toolhead clears
    double z_base        { 0.4 };  // top of the last flat layer
    double layer_height  { 0.2 };  // height of the flattened layers above z_base
    double cell          { 0.5 };  // resolution of the height field, mm
    double min_thickness { 0. };   // thinnest curved layer the nozzle prints well, mm (0 = no limit)
    double max_thickness { 0. };   // thickest curved layer the nozzle prints well, mm (0 = no limit)
    // Gaps in the top up to this width (slots between lamellae, grooves) are bridged in the height field,
    // so the curved layers follow the tops of the lamellae instead of dipping into every slot (0 = off).
    double gap_width     { 0. };
    // Slope of the conical layers, degrees (0 = layers follow the top of the model).
    double conical_angle { 0. };
    // Center of the cones relative to the center of the object's footprint, mm.
    Vec2d  conical_offset { Vec2d::Zero() };
    // Radius of the ridge the layers fall away from on both sides, mm (0 = cones around the center point).
    // A ring-shaped part, such as a torus, leans on the layer below on its outer and on its inner side.
    double conical_ring { 0. };
    // Overhang lean: the layers drop only outside the footprint of the first layers, by
    // tan(max_angle_deg) per mm of distance from it, so every overhang leans on the layer below
    // while the part above the footprint stays flat (conical_angle is ignored).
    bool   overhang_lean { false };
};

// Safety margin under the toolhead clearance angle, degrees.
constexpr double NONPLANAR_ANGLE_MARGIN_DEG = 2.;

// Steepest slope (degrees) the toolhead clears: the smallest atan(z / r) over the nozzle outline `shape`
// (r from the nozzle axis, z above the tip, mm). With no usable point, atan(clearance_z / clearance_y).
// `max_rise`: how much the curved layers can rise at most (the height of the object above the flat base); points of
// the outline higher than that are out of reach. Without a usable point, atan(clearance_z / clearance_y).
// The result is NONPLANAR_ANGLE_MARGIN_DEG (or a fifth of the angle, when smaller) lower than that geometric
// limit, at least 0.5 degree.
double nozzle_clearance_angle_deg(const std::vector<Vec2d> &shape, double clearance_z, double clearance_y,
                                  double max_rise = std::numeric_limits<double>::infinity());

class PrintConfig;
// The outline (r, z) of what the nozzle must clear: the hotend model when one is chosen, else nozzle_shape.
std::vector<Vec2d> toolhead_profile(const PrintConfig &config);

class NonPlanarField
{
public:
    // Parts in the slicing frame, mm. Returns nullptr and sets `error` when the object cannot be
    // printed with curved layers. The field is built by RevoEngine; without it, non-planar layers are not available.
    static std::shared_ptr<NonPlanarField> build(const std::vector<indexed_triangle_set> &parts,
                                                 const NonPlanarParams                   &params,
                                                 std::string                             &error);

    // Thickness ratio of the layers at p (1 outside the curved part, 1 in conical mode).
    double k(const Vec2d &p) const;
    // Thickness ratio of the curved layer through (p, z_flat): the factor its extrusion is scaled by.
    double flow_scale(const Vec2d &p, double z_flat) const;
    bool   conical() const { return m_conical; }
    double flatten_z(const Vec2d &p, double z) const;
    double curve_z(const Vec2d &p, double z_flat) const;
    // Flatten a mesh given in the slicing frame. Edges above z_base longer than max_edge in XY are
    // split first (consistently, so the mesh stays watertight) to follow the curvature.
    void   flatten(indexed_triangle_set &its, double max_edge = 1.) const;

    double z_base() const { return m_z_base; }
    // The field as RevoEngine wrote it, kept for the G-code of this slice; removed with the field.
    const std::string &file() const { return m_file; }
    ~NonPlanarField();
    // Top of the flattened object (in conical mode the highest flattened vertex).
    double top() const { return m_top; }
    double layer_height() const { return m_layer_height; }
    double k_min() const { return m_k_min; }
    double k_max() const { return m_k_max; }
    // Dominant downhill direction of the curved top, radians in [0, pi), or a negative value when the top
    // is flat. Lines along it run down the slope instead of across it.
    double slope_direction() const { return m_slope_direction; }
    // Share of the top (0..1) where the curved layers would have to be thinner or thicker than the nozzle allows:
    // the layers keep the nearest thickness the nozzle prints there, and the top gets ordinary steps.
    double clamped_share() const { return m_clamped_share; }

private:
    double              m_z_base { 0. };
    double              m_top { 0. };
    double              m_layer_height { 0. };
    double              m_k_min { 1. };
    double              m_k_max { 1. };
    double              m_slope_direction { -1. };
    double              m_clamped_share { 0. };
    double              m_ring { 0. };
    bool                m_conical { false };
    Vec2d               m_center { Vec2d::Zero() };
    double              m_tan { 0. };  // tan(conical_angle)
    double              m_ramp { 1. }; // R
    bool                m_lean { false }; // overhang lean: m_k holds the distance from the footprint
    double              cone_shift(const Vec2d &p) const
    {
        return -(m_lean ? this->grid(p) : std::abs((p - m_center).norm() - m_ring)) * m_tan;
    }
    // Bilinear sample of m_k.
    double              grid(const Vec2d &p) const;
    Vec2d               m_origin { Vec2d::Zero() };
    double              m_cell { 0.5 };
    int                 m_nx { 0 };
    int                 m_ny { 0 };
    std::vector<double> m_k;
    std::string         m_file;
    bool                load(const std::string &text);
};

// The flattened object's G-code is put back on its curved layers by RevoEngine, a separate program (see
// NonPlanarField::file()): GCode writes the field's file, the nozzle outline and the slope flow into the G-code header
// and the slicing frame origin into every layer.
} // namespace Slic3r
