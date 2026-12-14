#include "StressAligned.hpp"

#include <cmath>

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/Polygon.hpp"

namespace Slic3r {

double principal_axis_angle(const ExPolygon &expolygon, double min_aspect, double step)
{
    // Area moments in mm, relative to a corner of the bounding box to keep the products small.
    const Point origin = get_extents(expolygon.contour).min;
    double      a = 0., mx = 0., my = 0., mxx = 0., myy = 0., mxy = 0.;
    auto add = [&](const Polygon &polygon) {
        // Holes are clockwise, so they subtract.
        const Points &pts = polygon.points;
        for (size_t i = 0; i < pts.size(); ++i) {
            const Vec2d  p0 = (pts[i] - origin).cast<double>() * SCALING_FACTOR;
            const Vec2d  p1 = (pts[(i + 1) % pts.size()] - origin).cast<double>() * SCALING_FACTOR;
            const double c  = p0.x() * p1.y() - p1.x() * p0.y();
            a   += c / 2.;
            mx  += (p0.x() + p1.x()) * c / 6.;
            my  += (p0.y() + p1.y()) * c / 6.;
            mxx += (p0.x() * p0.x() + p0.x() * p1.x() + p1.x() * p1.x()) * c / 12.;
            myy += (p0.y() * p0.y() + p0.y() * p1.y() + p1.y() * p1.y()) * c / 12.;
            mxy += (p0.x() * p1.y() + 2. * p0.x() * p0.y() + 2. * p1.x() * p1.y() + p1.x() * p0.y()) * c / 24.;
        }
    };
    add(expolygon.contour);
    for (const Polygon &hole : expolygon.holes)
        add(hole);
    if (a <= 0.)
        return -1.;
    const double cx = mx / a, cy = my / a;
    const double sxx = mxx - a * cx * cx, syy = myy - a * cy * cy, sxy = mxy - a * cx * cy;
    const double mean = 0.5 * (sxx + syy), dev = std::hypot(0.5 * (sxx - syy), sxy);
    const double l_min = mean - dev, l_max = mean + dev;
    // The second moments of a rectangle scale with the square of its sides.
    if (l_max <= 0. || l_max < min_aspect * min_aspect * std::max(l_min, 0.))
        return -1.;
    double angle = 0.5 * std::atan2(2. * sxy, sxx - syy);
    if (step > 0.)
        angle = std::round(angle / step) * step;
    angle = std::fmod(angle, PI);
    if (angle < 0.)
        angle += PI;
    if (angle >= PI - 1e-9)
        angle = 0.;
    return angle;
}

} // namespace Slic3r
