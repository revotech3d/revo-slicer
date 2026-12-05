#include "HotendModel.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "libslic3r.h"

namespace Slic3r {

namespace {

// E3D V6, millimetres, tip at the origin, nozzle axis along Z.
constexpr double TIP_R        = 0.5;   // flat of the tip
constexpr double CONE_R       = 2.5;   // where the cone meets the hex
constexpr double HEX_Z        = 1.5;   // bottom of the hex above the tip
constexpr double HEX_AF       = 7.0;   // hex across flats
constexpr double BLOCK_Z      = 5.0;   // bottom of the heater block above the tip
// Heater block 16 x 20 mm, the nozzle 4.5 mm from one short side.
constexpr double BLOCK_X0 = -8.0, BLOCK_X1 = 8.0, BLOCK_Y0 = -4.5, BLOCK_Y1 = 15.5;
constexpr double SOCK         = 1.0;   // silicone sock: thicker on every side and below

bool inside_hex(const Vec2d &p)
{
    // Regular hexagon with flats at +-HEX_AF/2 along y and the other two pairs turned by 60 degrees.
    const double a = 0.5 * HEX_AF;
    for (double deg : {90., 30., -30.}) {
        const double t = deg * PI / 180.;
        if (std::abs(p.x() * std::cos(t) + p.y() * std::sin(t)) > a + EPSILON)
            return false;
    }
    return true;
}

} // namespace

double hotend_underside(HotendModel model, const Vec2d &p)
{
    if (model == HotendModel::Custom)
        return -1.;
    const double r = p.norm();
    double       z = std::numeric_limits<double>::infinity();
    if (r <= TIP_R)
        z = 0.;
    else if (r <= CONE_R)
        z = HEX_Z * (r - TIP_R) / (CONE_R - TIP_R);
    if (inside_hex(p))
        z = std::min(z, HEX_Z);
    const double grow = model == HotendModel::E3DV6Sock ? SOCK : 0.;
    if (p.x() >= BLOCK_X0 - grow && p.x() <= BLOCK_X1 + grow && p.y() >= BLOCK_Y0 - grow && p.y() <= BLOCK_Y1 + grow)
        z = std::min(z, BLOCK_Z - grow);
    return std::isfinite(z) ? z : -1.;
}

std::vector<Vec2d> hotend_profile(HotendModel model, double step)
{
    std::vector<Vec2d> out;
    if (model == HotendModel::Custom)
        return out;
    const double grow  = model == HotendModel::E3DV6Sock ? SOCK : 0.;
    const double reach = std::hypot(std::max(-BLOCK_X0, BLOCK_X1) + grow, std::max(-BLOCK_Y0, BLOCK_Y1) + grow);
    for (double r = step; r <= reach + EPSILON; r += step) {
        // The lowest point of the model at this radius, in any direction.
        double z = std::numeric_limits<double>::infinity();
        for (int i = 0; i < 360; ++i) {
            const double t = i * PI / 180.;
            const double u = hotend_underside(model, Vec2d(r * std::cos(t), r * std::sin(t)));
            if (u >= 0.)
                z = std::min(z, u);
        }
        if (std::isfinite(z) && z > 0.)
            out.emplace_back(r, z);
    }
    return out;
}

} // namespace Slic3r
