#include "MotorResonance.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace Slic3r {

std::vector<std::pair<double, double>> MotorResonance::parse_bands(const std::string &text)
{
    std::vector<std::pair<double, double>> bands;
    size_t                                 p = 0;
    while (p < text.size()) {
        size_t q = text.find_first_of(",;\n", p);
        if (q == std::string::npos)
            q = text.size();
        const std::string band = text.substr(p, q - p);
        const char       *s    = band.c_str();
        char             *end  = nullptr;
        const double      lo   = std::strtod(s, &end);
        if (end != s) {
            while (*end == ' ' || *end == '\t')
                ++end;
            if (*end == '-') {
                const char  *s2   = end + 1;
                char        *end2 = nullptr;
                const double hi   = std::strtod(s2, &end2);
                if (end2 != s2 && lo >= 0. && hi > lo)
                    bands.emplace_back(lo, hi);
            }
        }
        p = q + 1;
    }
    std::sort(bands.begin(), bands.end());
    return bands;
}

MotorResonance::MotorResonance(std::vector<std::pair<double, double>> bands, bool corexy) : m_bands(std::move(bands)), m_corexy(corexy) {}

double MotorResonance::speed(double speed, double dx, double dy, double min_ratio) const
{
    const double len = std::hypot(dx, dy);
    if (m_bands.empty() || speed <= 0. || len <= 0.)
        return speed;
    const double ux = dx / len, uy = dy / len;
    // Belt speed of each motor per mm/s of toolhead speed.
    const double k[2] = {m_corexy ? std::abs(ux + uy) : std::abs(ux), m_corexy ? std::abs(ux - uy) : std::abs(uy)};

    // Toolhead speeds at which a motor is inside a band, as open intervals.
    std::vector<std::pair<double, double>> forbidden;
    for (double km : k) {
        if (km < 1e-6)
            continue;
        for (const auto &[lo, hi] : m_bands)
            forbidden.emplace_back(lo / km, hi / km);
    }
    // Step down past every interval the speed falls in; an interval below may cover the new speed too.
    double v = speed;
    for (bool moved = true; moved;) {
        moved = false;
        for (const auto &[lo, hi] : forbidden)
            if (v > lo && v < hi) {
                v     = lo;
                moved = true;
            }
    }
    return v >= min_ratio * speed ? v : speed;
}

} // namespace Slic3r
