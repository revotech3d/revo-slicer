#pragma once

#include <string>
#include <utility>
#include <vector>

namespace Slic3r {

// Keeps the XY motors out of the speed bands at which they resonate. Such a band, measured with an accelerometer on
// the toolhead, shows on the outer walls as vertical fine artifacts (VFA). The bands are belt speeds of a single
// motor, so the toolhead speed at which a motor reaches them depends on the direction of the move: on a Cartesian
// printer the X motor runs at |vx| and the Y motor at |vy|, on a CoreXY printer motor A runs at |vx + vy| and
// motor B at |vx - vy|.
class MotorResonance
{
public:
    // "60-75, 140-160" -> {{60, 75}, {140, 160}} in mm/s; malformed bands are skipped.
    static std::vector<std::pair<double, double>> parse_bands(const std::string &text);

    MotorResonance() = default;
    MotorResonance(std::vector<std::pair<double, double>> bands, bool corexy);

    bool empty() const { return m_bands.empty(); }

    // The highest speed up to `speed` at which no motor of a move along (dx, dy) runs inside a band. The move keeps
    // `speed` when avoiding the bands would take it below `min_ratio` of it.
    double speed(double speed, double dx, double dy, double min_ratio = 0.5) const;

private:
    std::vector<std::pair<double, double>> m_bands;
    bool                                   m_corexy = false;
};

} // namespace Slic3r
