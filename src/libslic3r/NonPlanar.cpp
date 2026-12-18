#include "NonPlanar.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string_view>
#include <unordered_map>
#include <iterator>
#include <sstream>
#include <utility>

#include <boost/filesystem.hpp>
#include <boost/nowide/convert.hpp>
#include <boost/nowide/fstream.hpp>

#include "HotendModel.hpp"
#include "PrintConfig.hpp"
#include "I18N.hpp"
#include "LocalesUtils.hpp"
#include "Utils.hpp"
#include "format.hpp"
#include "libslic3r.h"

namespace Slic3r {

std::vector<Vec2d> toolhead_profile(const PrintConfig &config)
{
    if (config.hotend_model.value != HotendModel::Custom)
        return hotend_profile(config.hotend_model.value);
    return config.nozzle_shape.values;
}

double nozzle_clearance_angle_deg(const std::vector<Vec2d> &shape, double clearance_z, double clearance_y, double max_rise)
{
    double angle = -1.;
    for (const Vec2d &p : shape)
        // A part of the toolhead higher above the tip than the curved layers ever rise can never touch them.
        if (p.x() > EPSILON && p.y() > EPSILON && p.y() < max_rise) {
            const double a = std::atan2(p.y(), p.x());
            angle          = angle < 0. ? a : std::min(angle, a);
        }
    if (angle < 0.)
        angle = std::atan2(clearance_z, clearance_y);
    // Kept NONPLANAR_ANGLE_MARGIN_DEG below the angle at which the toolhead just touches: at that limit a probe
    // that hangs a little lower than measured, or a belt that is not quite flat, already scrapes the part.
    // The margin is NONPLANAR_ANGLE_MARGIN_DEG, or a fifth of the angle when that is smaller: under a low probe
    // the limit is a few degrees and a fixed 2° would leave almost nothing.
    const double deg = angle * 180. / PI;
    return std::max(0.5, deg - std::min(NONPLANAR_ANGLE_MARGIN_DEG, 0.2 * deg));
}


std::shared_ptr<NonPlanarField> NonPlanarField::build(const std::vector<indexed_triangle_set> &parts,
                                                      const NonPlanarParams                   &params,
                                                      std::string                             &error)
{
    const std::string exe = revo_engine_path();
    if (exe.empty()) {
        error = _u8L("Non-planar layers need RevoEngine, which is not installed.");
        return nullptr;
    }
    const boost::filesystem::path dir  = boost::filesystem::temp_directory_path();
    const std::string             name = boost::filesystem::unique_path("revo-np-%%%%-%%%%-%%%%").string();
    const std::string             req  = (dir / (name + ".req")).string();
    auto                          field = std::make_shared<NonPlanarField>();
    field->m_file                       = (dir / (name + ".field")).string();
    {
        boost::nowide::ofstream out(req, std::ios::binary);
        out.precision(9);
        out << "revo-nonplanar-request 1\nparams " << params.max_angle_deg << ' ' << params.z_base << ' ' << params.layer_height << ' '
            << params.cell << ' ' << params.min_thickness << ' ' << params.max_thickness << ' ' << params.gap_width << ' '
            << params.conical_angle << ' ' << params.conical_offset.x() << ' ' << params.conical_offset.y() << ' '
            << params.conical_ring << ' ' << int(params.overhang_lean) << '\n';
        for (const indexed_triangle_set &its : parts) {
            out << "part " << its.vertices.size() << ' ' << its.indices.size() << '\n';
            for (const stl_vertex &v : its.vertices)
                out << v.x() << ' ' << v.y() << ' ' << v.z() << '\n';
            for (const stl_triangle_vertex_indices &t : its.indices)
                out << t(0) << ' ' << t(1) << ' ' << t(2) << '\n';
        }
    }
    const int rc = run_revo_engine(exe, {"--nonplanar-field", req, field->m_file});
    boost::system::error_code ec;
    boost::filesystem::remove(req, ec);
    std::string text;
    {
        boost::nowide::ifstream in(field->m_file, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    if (text.rfind("error: ", 0) == 0) {
        // RevoEngine says why the object cannot get curved layers as a code with a value.
        std::istringstream in(text.substr(7));
        std::string        code;
        double             value = 0.;
        in >> code >> value;
        if (code == "empty")
            error = _u8L("Non-planar layers: the object is empty.");
        else if (code == "conical_room")
            // TRN Non-planar layers, conical mode. %1%: layer height in mm.
            error = format(_u8L("Non-planar layers: conical layers need room to grow thinner and thicker than the layer height (%1% mm). "
                                "Pick a layer height between the printer's layer height limits."),
                           float_to_string_decimal_point(value, 3));
        else if (code == "top_close")
            error = format(_u8L("Non-planar layers: the top of the object comes too close to the flat base (%1% mm). "
                                "Non-planar layers need an object whose top is at least two layers above the base everywhere."),
                           value);
        else
            error = _u8L("Non-planar layers: RevoEngine could not build the curved layers.");
        return nullptr;
    }
    if (rc != 0 || !field->load(text)) {
        error = _u8L("Non-planar layers: RevoEngine could not build the curved layers.");
        return nullptr;
    }
    return field;
}

NonPlanarField::~NonPlanarField()
{
    // REVO_KEEP_NP_FIELD: keep the file after slicing, so RevoEngine can be run on a G-code sliced from the command line.
    if (!m_file.empty() && !std::getenv("REVO_KEEP_NP_FIELD")) {
        boost::system::error_code ec;
        boost::filesystem::remove(m_file, ec);
    }
}

bool NonPlanarField::load(const std::string &text)
{
    std::istringstream in(text);
    std::string        tag;
    int                version = 0, conical = 0, lean = 0;
    double             cx = 0., cy = 0., ox = 0., oy = 0.;
    in >> tag >> version;
    if (tag != "revo-nonplanar-field" || version != 1)
        return false;
    in >> m_z_base >> m_top >> m_layer_height >> m_k_min >> m_k_max >> m_slope_direction >> m_clamped_share >> m_ring >> conical >> cx >>
        cy >> m_tan >> m_ramp >> lean >> ox >> oy >> m_cell >> m_nx >> m_ny;
    m_conical = conical != 0;
    m_lean    = lean != 0;
    m_center  = Vec2d(cx, cy);
    m_origin  = Vec2d(ox, oy);
    m_k.resize(size_t(std::max(0, m_nx)) * size_t(std::max(0, m_ny)));
    for (double &v : m_k)
        in >> v;
    return bool(in);
}

double NonPlanarField::k(const Vec2d &p) const
{
    return m_conical ? 1. : this->grid(p);
}

double NonPlanarField::grid(const Vec2d &p) const
{
    const double fx = std::clamp((p.x() - m_origin.x()) / m_cell, 0., double(m_nx - 1) - 1e-6);
    const double fy = std::clamp((p.y() - m_origin.y()) / m_cell, 0., double(m_ny - 1) - 1e-6);
    const int    i = int(fx), j = int(fy);
    const double u = fx - i, v = fy - j;
    auto at = [this](int i, int j) { return m_k[size_t(j) * m_nx + i]; };
    return at(i, j) * (1. - u) * (1. - v) + at(i + 1, j) * u * (1. - v) + at(i, j + 1) * (1. - u) * v + at(i + 1, j + 1) * u * v;
}

double NonPlanarField::flatten_z(const Vec2d &p, double z) const
{
    if (z <= m_z_base)
        return z;
    if (m_conical) {
        // Inverse of curve_z: linear inside the ramp, a plain shift above it.
        const double s = this->cone_shift(p);
        return z < m_z_base + m_ramp + s ? (z + s * m_z_base / m_ramp) / (1. + s / m_ramp) : z - s;
    }
    return m_z_base + (z - m_z_base) / this->k(p);
}

double NonPlanarField::curve_z(const Vec2d &p, double z_flat) const
{
    if (z_flat <= m_z_base)
        return z_flat;
    if (m_conical)
        return z_flat + this->cone_shift(p) * std::min(1., (z_flat - m_z_base) / m_ramp);
    return m_z_base + (z_flat - m_z_base) * this->k(p);
}

double NonPlanarField::flow_scale(const Vec2d &p, double z_flat) const
{
    if (!m_conical)
        return this->k(p);
    // Thickness of the curved layer whose flat top is z_flat, over the flat layer height.
    return (this->curve_z(p, z_flat) - this->curve_z(p, z_flat - m_layer_height)) / m_layer_height;
}

void NonPlanarField::flatten(indexed_triangle_set &its, double max_edge) const
{
    // Split the long edges above the base. The decision depends on the edge alone, so both triangles
    // sharing an edge split it at the same midpoint and the mesh stays watertight.
    const double max_edge2 = max_edge * max_edge;
    const float  z_base    = float(m_z_base);
    auto needs_split = [&](int a, int b) {
        const stl_vertex &va = its.vertices[a], &vb = its.vertices[b];
        return std::max(va.z(), vb.z()) > z_base && (va.head<2>() - vb.head<2>()).cast<double>().squaredNorm() > max_edge2;
    };
    for (int iter = 0; iter < 24; ++iter) {
        std::unordered_map<uint64_t, int>        midpoints;
        std::vector<stl_triangle_vertex_indices> out;
        out.reserve(its.indices.size() * 2);
        bool split_any = false;
        auto mid = [&](int a, int b) {
            const uint64_t key = (uint64_t(std::min(a, b)) << 32) | uint64_t(std::max(a, b));
            auto it = midpoints.find(key);
            if (it != midpoints.end())
                return it->second;
            const stl_vertex m = (its.vertices[a] + its.vertices[b]) * 0.5f;
            its.vertices.push_back(m);
            const int id = int(its.vertices.size()) - 1;
            midpoints.emplace(key, id);
            return id;
        };
        for (const stl_triangle_vertex_indices &t : its.indices) {
            const int  v[3] = {t(0), t(1), t(2)};
            const bool s[3] = {needs_split(v[0], v[1]), needs_split(v[1], v[2]), needs_split(v[2], v[0])};
            const int  n    = int(s[0]) + int(s[1]) + int(s[2]);
            if (n == 0) {
                out.push_back(t);
                continue;
            }
            split_any = true;
            if (n == 3) {
                const int m0 = mid(v[0], v[1]), m1 = mid(v[1], v[2]), m2 = mid(v[2], v[0]);
                out.emplace_back(v[0], m0, m2);
                out.emplace_back(m0, v[1], m1);
                out.emplace_back(m2, m1, v[2]);
                out.emplace_back(m0, m1, m2);
            } else if (n == 1) {
                const int r = s[0] ? 0 : s[1] ? 1 : 2;
                const int p0 = v[r], p1 = v[(r + 1) % 3], p2 = v[(r + 2) % 3];
                const int m  = mid(p0, p1);
                out.emplace_back(p0, m, p2);
                out.emplace_back(m, p1, p2);
            } else {
                // Edge (p0, p1) stays, (p1, p2) and (p2, p0) are split.
                const int r = !s[0] ? 0 : !s[1] ? 1 : 2;
                const int p0 = v[r], p1 = v[(r + 1) % 3], p2 = v[(r + 2) % 3];
                const int m12 = mid(p1, p2), m20 = mid(p2, p0);
                out.emplace_back(p0, p1, m12);
                out.emplace_back(p0, m12, m20);
                out.emplace_back(m20, m12, p2);
            }
        }
        its.indices = std::move(out);
        if (!split_any)
            break;
    }
    // Interpolation leaves the flattened top a few hundredths off; snap it onto the top layer.
    const double snap = 0.25 * m_layer_height;
    for (stl_vertex &v : its.vertices) {
        double z = this->flatten_z(Vec2d(v.x(), v.y()), double(v.z()));
        if (!m_conical && z > m_top && z < m_top + snap)
            z = m_top;
        v.z() = float(z);
    }
}

} // namespace Slic3r
