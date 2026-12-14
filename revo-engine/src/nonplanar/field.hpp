// [r]evo engine – non-planar layers: the height field the layers are curved by.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace revo {
namespace nonplanar {

constexpr double kEps = 1e-4;
constexpr double kPi  = 3.14159265358979323846;

struct V2
{
    double x = 0., y = 0.;
    V2() = default;
    V2(double x_, double y_) : x(x_), y(y_) {}
    V2 operator+(const V2 &o) const { return {x + o.x, y + o.y}; }
    V2 operator-(const V2 &o) const { return {x - o.x, y - o.y}; }
    V2 operator-() const { return {-x, -y}; }
    V2 operator*(double s) const { return {x * s, y * s}; }
    double norm() const { return std::hypot(x, y); }
    V2 cmin(const V2 &o) const { return {std::min(x, o.x), std::min(y, o.y)}; }
    V2 cmax(const V2 &o) const { return {std::max(x, o.x), std::max(y, o.y)}; }
};
inline V2 operator*(double s, const V2 &v) { return v * s; }
struct V3
{
    double x = 0., y = 0., z = 0.;
    V3() = default;
    V3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}
};
inline double hypot2(const V3 &a, const V3 &b) { return std::hypot(a.x - b.x, a.y - b.y); }
using Tri = std::array<int, 3>;
struct Mesh
{
    std::vector<V3>  vertices;
    std::vector<Tri> indices;
};

struct Params
{
    double max_angle_deg = 12.8, z_base = 0.4, layer_height = 0.2, cell = 0.5, min_thickness = 0., max_thickness = 0.;
    double gap_width = 0., conical_angle = 0.;
    V2     conical_offset;
    double conical_ring = 0.;
    bool   overhang_lean = false;
};

class Field
{
public:
    static std::shared_ptr<Field> build(const std::vector<Mesh> &parts, const Params &params, std::string &error);
    double k(const V2 &p) const;
    double flow_scale(const V2 &p, double z_flat) const;
    double flatten_z(const V2 &p, double z) const;
    double curve_z(const V2 &p, double z_flat) const;
    double z_base() const { return m_z_base; }
    // Where the curved layers could not follow the top (clamped thickness): the real height of the top there, and
    // whether this point is such a place. The top surface lines are lifted onto it so the steps below stay hidden.
    bool   clamped(const V2 &p) const;
    double surface_z(const V2 &p) const;

    // Text form the slicer reads back: every member, then the grid.
    std::string save() const;
    static std::shared_ptr<Field> load(const std::string &text);

    double m_z_base = 0., m_top = 0., m_layer_height = 0., m_k_min = 1., m_k_max = 1., m_slope_direction = -1.;
    double m_clamped_share = 0., m_ring = 0.;
    bool   m_conical = false;
    V2     m_center;
    double m_tan = 0., m_ramp = 1.;
    bool   m_lean = false;
    V2     m_origin;
    double m_cell = 0.5;
    int    m_nx = 0, m_ny = 0;
    std::vector<double> m_k;
    std::vector<double> m_k_raw; // thickness factor the top asked for, before clamping

private:
    double cone_shift(const V2 &p) const { return -(m_lean ? this->grid(p) : std::abs((p - m_center).norm() - m_ring)) * m_tan; }
    void   build_footprint_distance(const std::vector<Mesh> &parts, const V2 &bb_min, const V2 &bb_max, const Params &params);
    double grid(const V2 &p) const;
    double grid_of(const std::vector<double> &v, const V2 &p) const;
};

} // namespace nonplanar
} // namespace revo
