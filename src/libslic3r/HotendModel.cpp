#include "HotendModel.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "libslic3r.h"

namespace Slic3r {

namespace {

// Millimetres, tip at the origin, nozzle axis along Z. Both hotends take a V6-style nozzle (cone and 7 mm hex).
constexpr double TIP_R  = 0.5;   // flat of the tip
constexpr double CONE_R = 2.5;   // where the cone meets the hex
constexpr double HEX_Z  = 1.5;   // bottom of the hex above the tip
constexpr double HEX_AF = 7.0;   // hex across flats
constexpr double SOCK   = 1.0;   // silicone sock: thicker on every side and below

struct Block { double x0, x1, y0, y1, z; };

// E3D V6: heater block 16 x 20 mm, the nozzle 4.5 mm from one short side, bottom 5 mm above the tip.
// DropEffect neXtG UHF: Dragon-size block centred on the nozzle, about 23 x 16 mm, bottom 5 mm above the tip
// (estimated from the published 23 mm width and the Dragon footprint; to be checked on the printer).
Block block_of(HotendModel model)
{
    switch (model) {
    case HotendModel::DropEffectNextGUHF:
    case HotendModel::DropEffectNextGUHFCartographer: return {-11.5, 11.5, -8.0, 8.0, 5.0};
    default:                              return {-8.0, 8.0, -4.5, 15.5, 5.0};
    }
}

bool with_sock(HotendModel model) { return model == HotendModel::E3DV6Sock; }

// Cartographer3D on the Voron Stealthburner mount of Revon printers: coil 21.1 mm behind the nozzle
// (y_offset in printer.cfg), its underside 2.6 mm above the tip (the lower end of the 2.6 to 3 mm the
// Cartographer documentation requires). The board is taken as 24 x 20 mm around the coil.
constexpr Block CARTOGRAPHER { -12.0, 12.0, 11.1, 31.1, 2.6 };
bool with_probe(HotendModel model) { return model == HotendModel::DropEffectNextGUHFCartographer; }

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
    const Block  b    = block_of(model);
    const double grow = with_sock(model) ? SOCK : 0.;
    if (p.x() >= b.x0 - grow && p.x() <= b.x1 + grow && p.y() >= b.y0 - grow && p.y() <= b.y1 + grow)
        z = std::min(z, b.z - grow);
    if (with_probe(model) && p.x() >= CARTOGRAPHER.x0 && p.x() <= CARTOGRAPHER.x1 && p.y() >= CARTOGRAPHER.y0 &&
        p.y() <= CARTOGRAPHER.y1)
        z = std::min(z, CARTOGRAPHER.z);
    return std::isfinite(z) ? z : -1.;
}

std::vector<Vec2d> hotend_profile(HotendModel model, double step)
{
    std::vector<Vec2d> out;
    if (model == HotendModel::Custom)
        return out;
    const Block  b     = block_of(model);
    const double grow  = with_sock(model) ? SOCK : 0.;
    double       reach = std::hypot(std::max(-b.x0, b.x1) + grow, std::max(-b.y0, b.y1) + grow);
    if (with_probe(model))
        reach = std::max(reach, std::hypot(CARTOGRAPHER.x1, CARTOGRAPHER.y1));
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
