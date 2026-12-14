#pragma once

#include <utility>

#include "FillBase.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/Polyline.hpp"

namespace Slic3r {

// [r]evo radial top surfaces: lines that run out from the center of the object (moved by `pattern_center_offset`),
// like the spokes of a wheel, so on a funnel, a dome or a cone they run down the slope instead of across it.
// The spokes spread out, so wherever the gap between two of them grows to twice the line spacing a new spoke starts
// halfway between them. With `curl` the spokes are logarithmic spirals that keep a constant angle to the radius
// ("turbine"). Neighbouring spokes run in opposite directions, so the nozzle goes out along one and back along the next.
class FillRadial : public Fill
{
public:
    explicit FillRadial(double curl_deg = 0.) : m_curl_deg(curl_deg) {}
    ~FillRadial() override = default;
    Fill *clone() const override { return new FillRadial(*this); }
    bool  is_self_crossing() override { return false; }
    bool  no_sort() const override { return true; }

    // Spokes for the area around `center` from radius `r_in` to `r_out` (scaled), `spacing` apart at their start.
    static Polylines spokes(const Point &center, double r_in, double r_out, double spacing, double curl_deg, double step);

protected:
    void _fill_surface_single(const FillParams              &params,
                              unsigned int                   thickness_layers,
                              const std::pair<float, Point> &direction,
                              ExPolygon                      expolygon,
                              Polylines                     &polylines_out) override;

private:
    double m_curl_deg;
};

} // namespace Slic3r
