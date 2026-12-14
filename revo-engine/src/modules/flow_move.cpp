// [r]evo engine – retraction on the move: the nozzle does not stop to pull or push the filament.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// The slicer retracts, travels and deretracts as three moves, the first and the last with the head standing still.
// Here the retraction rides on the start of the travel and the deretraction on its last millimetre, so the filament
// is back at the nozzle exactly where the next path starts and nothing is pushed out over the way there. Each part takes the travel length its own speed needs at the
// travel speed, at most half the travel; on a short travel the firmware slows the move to the extruder's limit, which
// is still no slower than the three moves were.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../module.hpp"

namespace revo {
namespace {

struct Pt
{
    double x, y;
};

class FlowMove : public Module
{
public:
    explicit FlowMove(const Settings &s)
    {
        m_on = s.num("continuous_paths", 0, 0.) != 0. && s.num("use_relative_e_distances") != 0. &&
               s.num("use_firmware_retraction", 0, 0.) == 0. && s.num("belt_printer", 0, 0.) == 0.;
        m_vt = s.num("travel_speed", 0, 200.);
        m_vr = s.num("retraction_speed", 0, 30.);
        m_vd = s.num("deretraction_speed", 0, 0.);
        if (m_vd <= 0.)
            m_vd = m_vr;
        m_pos.relative_e = true;
    }
    const char *name() const override { return "flow-move"; }
    bool        enabled() const override { return m_on; }

    std::string process_layer(std::string gcode) override
    {
        std::vector<std::string> raw;
        for (size_t p = 0; p <= gcode.size();) {
            size_t q = gcode.find('\n', p);
            if (q == std::string::npos)
                q = gcode.size();
            raw.push_back(gcode.substr(p, q - p));
            p = q + 1;
        }
        const bool nl = !gcode.empty() && gcode.back() == '\n';
        if (nl && !raw.empty() && raw.back().empty())
            raw.pop_back();
        std::vector<Line>     L;
        std::vector<Position> B;
        Position              pos = m_pos;
        for (const std::string &r : raw) {
            L.push_back(Line::parse(r));
            B.push_back(pos);
            pos.apply(L.back());
        }
        m_pos = pos;

        std::vector<std::string> out;
        out.reserve(raw.size());
        size_t done = m_merged;
        for (size_t i = 0; i < raw.size();) {
            // A retraction in place, then only travel moves and harmless commands, then its deretraction in place.
            if (!(e_only(L[i]) && B[i].de(L[i]) < 0.)) {
                out.push_back(raw[i++]);
                continue;
            }
            const double r = -B[i].de(L[i]);
            size_t       j = i + 1;
            bool         ok = true;
            std::vector<size_t> legs;
            double              lift = B[i].z;
            for (; j < raw.size(); ++j) {
                const Line &m = L[j];
                if (e_only(m) && B[j].de(m) > 0.)
                    break;
                if (raw[j].rfind(";", 0) == 0 && raw[j].rfind(";WIDTH", 0) != 0) {
                    ok = false; // type, layer or wipe markers: leave the gap alone
                    break;
                }
                if (is_move(m)) {
                    if (m.has('E')) {
                        ok = false;
                        break;
                    }
                    if (m.has('Z'))
                        lift = std::max(lift, B[j].z + B[j].dz(m));
                    if (m.has('X') || m.has('Y'))
                        legs.push_back(j);
                    continue;
                }
                if (m.cmd.empty() || m.cmd == "M204" || m.cmd == "SET_VELOCITY_LIMIT" || m.cmd == "M73")
                    continue;
                ok = false;
                break;
            }
            if (!ok || j >= raw.size() || legs.empty() || std::abs(B[j].de(L[j]) - r) > 1e-4 || std::abs(B[j].z - B[i].z) > 1e-6) {
                out.push_back(raw[i++]);
                continue;
            }
            // The travel polyline.
            std::vector<Pt>     pts{{B[legs.front()].x, B[legs.front()].y}};
            std::vector<double> feed;
            double              total = 0.;
            for (size_t k : legs) {
                Position e = B[k];
                e.apply(L[k]);
                total += std::hypot(e.x - pts.back().x, e.y - pts.back().y);
                pts.push_back({e.x, e.y});
                feed.push_back(e.f);
            }
            if (total < 0.2) {
                out.push_back(raw[i++]);
                continue;
            }
            const double a = std::min(0.5 * total, r * m_vt / m_vr); // travel carrying the retraction
            // The deretraction only on the last millimetre: filament pushed back earlier would ooze over whatever the
            // travel crosses, between parts as well.
            const double b = std::min({0.5 * total, r * m_vt / m_vd, max_prime});
            // Commands that were between the moves (acceleration and the like) go first.
            for (size_t k = i + 1; k < j; ++k)
                if (!is_move(L[k]))
                    out.push_back(raw[k]);
            // A lift climbs with the retraction and comes down with the deretraction.
            const double z0 = B[i].z, zl = lift;
            const bool   lifted = zl > z0 + 1e-6;
            auto         z_at = [&](double d) {
                if (d < a)
                    return z0 + (zl - z0) * d / a;
                if (d > total - b)
                    return z0 + (zl - z0) * (total - d) / b;
                return zl;
            };
            // Cut the polyline at a and total-b and spread E over the two ends.
            double s = 0.;
            char   buf[96];
            for (size_t q = 1; q < pts.size(); ++q) {
                const Pt     p0 = pts[q - 1], p1 = pts[q];
                const double l  = std::hypot(p1.x - p0.x, p1.y - p0.y);
                std::vector<double> cuts{0.};
                for (double c : {a, total - b})
                    if (c > s + 1e-6 && c < s + l - 1e-6)
                        cuts.push_back(c - s);
                cuts.push_back(l);
                std::sort(cuts.begin(), cuts.end());
                for (size_t c = 1; c < cuts.size(); ++c) {
                    const double t0 = cuts[c - 1], t1 = cuts[c], mid = s + 0.5 * (t0 + t1), seg = t1 - t0;
                    if (seg < 1e-6)
                        continue;
                    const double x = p0.x + (p1.x - p0.x) * t1 / l, y = p0.y + (p1.y - p0.y) * t1 / l;
                    double       de = 0.;
                    if (mid < a)
                        de = -r * seg / a;
                    else if (mid > total - b)
                        de = r * seg / b;
                    char zs[24] = "";
                    if (lifted)
                        std::snprintf(zs, sizeof(zs), " Z%.3f", z_at(s + t1));
                    if (de != 0.)
                        std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f%s E%.5f F%.0f", x, y, zs, de, feed[q - 1]);
                    else
                        std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f%s F%.0f", x, y, zs, feed[q - 1]);
                    out.push_back(buf);
                }
                s += l;
            }
            // The feed rate the deretraction set stays for what follows.
            if (L[j].has('F'))
                out.push_back(feed_only(L[j]));
            ++m_merged;
            i = j + 1;
        }
        if (m_merged == done)
            return gcode;
        std::string res;
        res.reserve(gcode.size());
        for (size_t k = 0; k < out.size(); ++k) {
            res += out[k];
            if (k + 1 < out.size() || nl)
                res += '\n';
        }
        return res;
    }

    std::string summary() const override
    {
        return std::to_string(m_merged) + " retractions made on the move";
    }
    std::vector<std::pair<std::string, double>> values() const override { return {{"retractions_on_move", double(m_merged)}}; }

private:
    static bool is_move(const Line &l) { return l.cmd == "G1" || l.cmd == "G0"; }
    static bool e_only(const Line &l) { return is_move(l) && l.has('E') && !l.has('X') && !l.has('Y') && !l.has('Z'); }
    static std::string feed_only(const Line &l)
    {
        char b[32];
        std::snprintf(b, sizeof(b), "G1 F%g", l.get('F'));
        return b;
    }

    bool     m_on = false;
    static constexpr double max_prime = 1.;
    double   m_vt = 200., m_vr = 30., m_vd = 30.;
    Position m_pos;
    size_t   m_merged = 0;
};

} // namespace

std::unique_ptr<Module> make_flow_move(const Settings &s) { return std::make_unique<FlowMove>(s); }

} // namespace revo
