#pragma once

#include <utility>

#include "FillBase.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/Polyline.hpp"

namespace Slic3r {

// [r]evo flowing top surfaces: parallel lines that bend smoothly around the holes of the surface, like water flowing
// past posts. The lines are the level lines of a stream function: a harmonic function equal to the cross coordinate on
// the outer contour and constant on each hole. Where the lines crowd next to a hole, every other line ends, so the
// gap between neighbours stays close to the line spacing.
class FillFlowLines : public Fill
{
public:
    ~FillFlowLines() override = default;
    Fill *clone() const override { return new FillFlowLines(*this); }
    bool  is_self_crossing() override { return false; }

protected:
    void _fill_surface_single(const FillParams              &params,
                              unsigned int                   thickness_layers,
                              const std::pair<float, Point> &direction,
                              ExPolygon                      expolygon,
                              Polylines                     &polylines_out) override;
};

} // namespace Slic3r
