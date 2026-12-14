// [r]evo engine – ramp into the next layer.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
//
// The slicer goes up a layer with a straight Z move and starts the first loop of the layer at full height, which
// leaves a seam and a pause at one point. Here the first loop of a layer starts at the height of the layer below and
// climbs to its own height over the first `layer_change_ramp_length` mm, its flow rising with the height it gains.
// When the loop comes round, the nozzle goes over the ramp once more at full height with the flow the ramp left
// out, so the layer ends up whole. Only a closed loop is ramped (a wall); a layer that starts with anything else keeps
// the slicer's Z move.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "../module.hpp"

namespace revo {
namespace {

struct Piece
{
    double x, y, e, f; // end point, extrusion at full height, feed rate
};

class Ramp : public Module
{
public:
    explicit Ramp(const Settings &s)
    {
        m_on  = s.num("layer_change_ramp", 0, 0.) != 0. && s.num("use_relative_e_distances") != 0. &&
               s.num("belt_printer", 0, 0.) == 0. && s.num("spiral_mode", 0, 0.) == 0. && s.num("nonplanar_layers", 0, 0.) == 0.;
        m_len = std::clamp(s.num("layer_change_ramp_length", 0, 20.), 2., 200.);
        m_pos.relative_e = true;
    }
    const char *name() const override { return "ramp"; }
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

        // Positions before every line.
        std::vector<Line>     L;
        std::vector<Position> B;
        Position              pos = m_pos;
        for (const std::string &r : raw) {
            L.push_back(Line::parse(r));
            B.push_back(pos);
            pos.apply(L.back());
        }
        const double z_below = m_z;
        double       z_last  = z_below;
        for (size_t i = 0; i < L.size(); ++i)
            if (is_ext(L[i], B[i]))
                z_last = B[i].z;
        m_pos = pos;
        m_z   = z_last;

        auto done = [&] { return gcode; };
        if (z_below <= 0.)
            return done();
        // The first loop: the first run of extrusions.
        size_t f = 0;
        while (f < L.size() && !is_ext(L[f], B[f]))
            ++f;
        if (f >= L.size())
            return done();
        size_t e = f;
        double len = 0.;
        for (size_t i = f; i < L.size(); ++i) {
            if (L[i].cmd.empty() || (L[i].cmd == "G1" && !L[i].has('X') && !L[i].has('Y') && !L[i].has('Z') && !L[i].has('E')))
                continue; // comments (;WIDTH, ;HEIGHT) and feed rates inside the run
            if (!is_ext(L[i], B[i]) || L[i].has('Z'))
                break;
            len += len2(B[i].dx(L[i]), B[i].dy(L[i]));
            e = i;
        }
        Position end = B[e];
        end.apply(L[e]);
        const double z_new = B[f].z, h = z_new - z_below;
        const double ramp  = std::min(m_len, 0.5 * len);
        if (h <= 1e-4 || h > 1.5 || ramp < 2. || len2(end.x - B[f].x, end.y - B[f].y) > 1.)
            return done();

        std::vector<std::string> out;
        out.reserve(raw.size() + 64);
        char buf[160];
        // Before the loop: every move to the new height stays at the layer below (a Z hop keeps its lift).
        for (size_t i = 0; i < f; ++i) {
            if ((L[i].cmd == "G0" || L[i].cmd == "G1") && L[i].has('Z') && std::abs(L[i].get('Z') - z_new) < 1e-4) {
                std::string r = raw[i];
                const size_t p = r.find(" Z");
                size_t       q = p + 2;
                while (q < r.size() && r[q] != ' ' && r[q] != ';')
                    ++q;
                std::snprintf(buf, sizeof(buf), " Z%.3f", z_below);
                out.push_back(r.substr(0, p) + buf + r.substr(q));
                continue;
            }
            out.push_back(raw[i]);
        }
        // The loop: pieces of at most 0.5 mm along the ramp, climbing; then the rest at full height.
        std::vector<Piece> pieces;
        double             s = 0.;
        bool               up = false;
        for (size_t i = f; i <= e; ++i) {
            if (L[i].cmd.empty() || !is_ext(L[i], B[i])) {
                out.push_back(raw[i]);
                continue;
            }
            Position     a = B[i], b = B[i];
            b.apply(L[i]);
            const double d = len2(b.x - a.x, b.y - a.y), de = B[i].de(L[i]);
            if (s >= ramp) {
                if (!up) {
                    std::snprintf(buf, sizeof(buf), "G1 Z%.3f", z_new);
                    out.push_back(buf);
                    up = true;
                }
                out.push_back(raw[i]);
                s += d;
                continue;
            }
            // Split this line where the ramp ends and into short pieces before that.
            const double in  = std::min(d, ramp - s);
            const int    n   = std::max(1, int(std::ceil(in / 0.5)));
            for (int k = 1; k <= n; ++k) {
                const double t  = in * k / n / d, t0 = in * (k - 1) / n / d;
                const double sm = s + d * 0.5 * (t + t0);
                const double frac = std::clamp(sm / ramp, 0., 1.);
                const double x = a.x + (b.x - a.x) * t, y = a.y + (b.y - a.y) * t;
                const double z = z_below + h * std::clamp((s + d * t) / ramp, 0., 1.);
                const double ep = de * (t - t0);
                std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f Z%.3f E%.5f F%.0f", x, y, z, ep * frac, b.f);
                out.push_back(buf);
                pieces.push_back({x, y, ep, b.f});
            }
            if (in < d) {
                std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f Z%.3f E%.5f F%.0f", b.x, b.y, z_new, de * (1. - in / d), b.f);
                out.push_back(buf);
                up = true;
            }
            s += d;
        }
        if (!up) {
            std::snprintf(buf, sizeof(buf), "G1 Z%.3f", z_new);
            out.push_back(buf);
        }
        // Over the ramp once more at full height: from the loop's start, the flow the ramp left out.
        std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f", B[f].x, B[f].y);
        out.push_back(buf);
        double   s2  = 0.;
        Position cur = B[f];
        for (const Piece &p : pieces) {
            const double d    = len2(p.x - cur.x, p.y - cur.y);
            const double frac = std::clamp((s2 + 0.5 * d) / ramp, 0., 1.);
            std::snprintf(buf, sizeof(buf), "G1 X%.3f Y%.3f E%.5f F%.0f", p.x, p.y, p.e * (1. - frac), p.f);
            out.push_back(buf);
            s2 += d;
            cur.x = p.x, cur.y = p.y;
        }
        for (size_t i = e + 1; i < raw.size(); ++i)
            out.push_back(raw[i]);
        ++m_ramps;

        std::string res;
        res.reserve(gcode.size() + out.size() * 8);
        for (size_t i = 0; i < out.size(); ++i) {
            res += out[i];
            if (i + 1 < out.size() || nl)
                res += '\n';
        }
        return res;
    }

    std::string summary() const override
    {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%zu layers entered with a ramp", m_ramps);
        return buf;
    }
    std::vector<std::pair<std::string, double>> values() const override { return {{"ramp_layers", double(m_ramps)}}; }

private:
    static bool is_ext(const Line &l, const Position &p)
    {
        return (l.cmd == "G1" || l.cmd == "G0") && (l.has('X') || l.has('Y')) && p.de(l) > 0.;
    }

    bool     m_on = false;
    double   m_len = 20., m_z = 0.;
    Position m_pos;
    size_t   m_ramps = 0;
};

} // namespace

std::unique_ptr<Module> make_ramp(const Settings &s) { return std::make_unique<Ramp>(s); }

} // namespace revo
