// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
#include "gcode.hpp"

#include <cctype>
#include <algorithm>
#include <cmath>
#include <vector>
#include <cstdlib>
#include <sstream>

namespace revo {

namespace {
// G-code numbers are plain decimals ("-12.345"); strtod handles anything else. Same value as strtod for up to
// 15 significant digits, several times faster, which matters at millions of lines.
double read_number(const char *s, const char **stop)
{
    const char *p   = s;
    bool        neg = false;
    if (*p == '-' || *p == '+')
        neg = *p++ == '-';
    long long   m = 0;
    int         digits = 0, frac = 0;
    while (*p >= '0' && *p <= '9')
        m = m * 10 + (*p++ - '0'), ++digits;
    if (*p == '.') {
        ++p;
        while (*p >= '0' && *p <= '9')
            m = m * 10 + (*p++ - '0'), ++digits, ++frac;
    }
    if (digits == 0 || digits > 15 || *p == 'e' || *p == 'E') {
        char        *e = nullptr;
        const double v = std::strtod(s, &e);
        *stop          = e;
        return v;
    }
    static const double pow10[] = {1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15};
    *stop = p;
    const double v = double(m) / pow10[frac];
    return neg ? -v : v;
}
} // namespace

Line Line::parse(const std::string &raw)
{
    Line l;
    l.raw = raw;
    size_t p = 0, end = raw.find(';');
    if (end == std::string::npos)
        end = raw.size();
    while (p < end && std::isspace((unsigned char) raw[p]))
        ++p;
    size_t q = p;
    while (q < end && !std::isspace((unsigned char) raw[q]))
        ++q;
    l.cmd = raw.substr(p, q - p);
    for (char &c : l.cmd)
        c = char(std::toupper((unsigned char) c));
    if (l.cmd.empty() || (l.cmd[0] != 'G' && l.cmd[0] != 'M'))
        return l;
    p = q;
    while (p < end) {
        while (p < end && std::isspace((unsigned char) raw[p]))
            ++p;
        if (p >= end)
            break;
        const char c = char(std::toupper((unsigned char) raw[p]));
        const char  *stop = nullptr;
        const double v    = read_number(raw.c_str() + p + 1, &stop);
        if (std::isalpha((unsigned char) c) && stop != raw.c_str() + p + 1)
            l.params[c] = v;
        while (p < end && !std::isspace((unsigned char) raw[p]))
            ++p;
    }
    return l;
}

void Position::apply(const Line &l)
{
    const std::string &c = l.cmd;
    if (c == "G0" || c == "G1" || c == "G2" || c == "G3") {
        const double nx = x + dx(l), ny = y + dy(l), nz = z + dz(l), ne = e + de(l);
        x = nx, y = ny, z = nz, e = ne;
        if (l.has('F'))
            f = l.get('F');
    } else if (c == "G90")
        relative_xyz = false, relative_e = false;
    else if (c == "G91")
        relative_xyz = true, relative_e = true;
    else if (c == "M82")
        relative_e = false;
    else if (c == "M83")
        relative_e = true;
    else if (c == "G92") {
        if (l.has('X')) x = l.get('X');
        if (l.has('Y')) y = l.get('Y');
        if (l.has('Z')) z = l.get('Z');
        if (l.has('E')) e = l.get('E');
    }
}

Settings Settings::from_gcode(const std::string &gcode)
{
    Settings s;
    const size_t a = gcode.rfind("; CONFIG_BLOCK_START");
    const size_t b = gcode.rfind("; CONFIG_BLOCK_END");
    if (a == std::string::npos || b == std::string::npos || b < a)
        return s;
    std::istringstream in(gcode.substr(a, b - a));
    std::string        line;
    while (std::getline(in, line)) {
        if (line.size() < 3 || line[0] != ';')
            continue;
        const size_t eq = line.find(" = ");
        if (eq == std::string::npos)
            continue;
        std::string key = line.substr(1, eq - 1);
        while (!key.empty() && key.front() == ' ')
            key.erase(key.begin());
        std::string value = line.substr(eq + 3);
        if (!value.empty() && value.back() == '\r')
            value.pop_back();
        s.m_values[key] = value;
    }
    return s;
}

std::string Settings::str(const std::string &key, const std::string &fallback) const
{
    auto it = m_values.find(key);
    return it == m_values.end() ? fallback : it->second;
}

std::vector<std::string> Settings::strings(const std::string &key) const
{
    std::vector<std::string> out;
    auto it = m_values.find(key);
    if (it == m_values.end())
        return out;
    const std::string &v = it->second;
    if (!v.empty() && v[0] == '"') {
        // "a";"b" with \" and \\ escapes inside
        size_t p = 0;
        while (p < v.size()) {
            if (v[p] != '"') { ++p; continue; }
            std::string item;
            size_t      q = p + 1;
            for (; q < v.size() && v[q] != '"'; ++q) {
                if (v[q] == '\\' && q + 1 < v.size()) {
                    ++q;
                    item += v[q] == 'n' ? '\n' : v[q];
                } else
                    item += v[q];
            }
            out.push_back(item);
            p = q + 1;
        }
        return out;
    }
    std::string item;
    for (char c : v) {
        if (c == ',') { out.push_back(item); item.clear(); }
        else item += c;
    }
    out.push_back(item);
    return out;
}

double Settings::num(const std::string &key, size_t i, double fallback) const
{
    const std::vector<std::string> v = strings(key);
    if (v.empty())
        return fallback;
    const std::string &s = v[i < v.size() ? i : v.size() - 1];
    if (s.empty() || s == "nil")
        return fallback;
    char        *end = nullptr;
    const double d   = std::strtod(s.c_str(), &end);
    return end == s.c_str() ? fallback : d;
}

// Print time of a G-code with Klipper's motion model: each move has its own speed and acceleration, the head keeps
// speed through a corner as square corner velocity allows, and a look-ahead pass plans every move's entry and exit
// speed. The same model before and after the modules, so the difference shows what they saved.
double estimate_seconds(const std::string &g, double scv)
{
    struct Move
    {
        double len, v2, accel, jd, mcr;
        double ux0, uy0, uz0, ux1, uy1, uz1; // direction at start and end
        bool   e_only;
    };
    std::vector<Move> moves;
    Position          pos;
    double            accel = 5000., mcr = 0.5;
    size_t            a     = 0;
    while (a < g.size()) {
        size_t b = g.find('\n', a);
        if (b == std::string::npos)
            b = g.size();
        const Line l = Line::parse(g.substr(a, b - a));
        a = b + 1;
        if (l.cmd == "M204") {
            if (l.has('S')) accel = l.get('S');
            else if (l.has('P')) accel = l.get('P');
            continue;
        }
        if (l.cmd == "SET_VELOCITY_LIMIT") {
            if (const size_t p = l.raw.find("ACCEL="); p != std::string::npos)
                accel = std::atof(l.raw.c_str() + p + 6);
            if (const size_t p = l.raw.find("SQUARE_CORNER_VELOCITY="); p != std::string::npos)
                scv = std::atof(l.raw.c_str() + p + 23);
            if (const size_t p = l.raw.find("MINIMUM_CRUISE_RATIO="); p != std::string::npos)
                mcr = std::atof(l.raw.c_str() + p + 21);
            continue;
        }
        const bool arc = l.cmd == "G2" || l.cmd == "G3";
        if (l.cmd != "G0" && l.cmd != "G1" && !arc) {
            pos.apply(l);
            continue;
        }
        const double dx = pos.dx(l), dy = pos.dy(l), dz = pos.dz(l), e = std::abs(pos.de(l));
        double       d  = std::sqrt(dx * dx + dy * dy + dz * dz);
        Move         m{};
        if (arc) {
            const double i = l.has('I') ? l.get('I') : 0., j = l.has('J') ? l.get('J') : 0., r = std::hypot(i, j);
            const double a0 = std::atan2(-j, -i), a1 = std::atan2(dy - j, dx - i);
            double sweep = l.cmd == "G3" ? a1 - a0 : a0 - a1;
            if (sweep <= 0.) sweep += 2. * M_PI;
            d = std::hypot(sweep * r, dz);
            // Tangents at both ends: perpendicular to the radius, in the turning direction.
            const double s = l.cmd == "G3" ? 1. : -1., rx0 = -i, ry0 = -j, rx1 = dx - i, ry1 = dy - j;
            m.ux0 = -s * ry0 / r, m.uy0 = s * rx0 / r, m.ux1 = -s * ry1 / r, m.uy1 = s * rx1 / r;
        } else if (d > 0.) {
            m.ux0 = m.ux1 = dx / d, m.uy0 = m.uy1 = dy / d, m.uz0 = m.uz1 = dz / d;
        }
        pos.apply(l);
        const double v = pos.f / 60.;
        m.e_only = d <= 0.;
        m.len    = d > 0. ? d : e;
        if (m.len <= 0. || v <= 0.)
            continue;
        m.v2    = v * v;
        m.accel = accel > 0. ? accel : 1e9;
        m.mcr   = std::clamp(mcr, 0., 0.99);
        m.jd    = scv * scv * (std::sqrt(2.) - 1.) / m.accel;
        moves.push_back(m);
    }
    const size_t n = moves.size();
    // Highest speed (squared) at the junction before each move.
    std::vector<double> junction(n + 1, 0.);
    for (size_t k = 1; k < n; ++k) {
        const Move &p = moves[k - 1], &q = moves[k];
        if (p.e_only || q.e_only)
            continue;
        const double cos_t = -(p.ux1 * q.ux0 + p.uy1 * q.uy0 + p.uz1 * q.uz0); // Klipper's junction cosine
        double       lim   = std::min(p.v2, q.v2);
        if (cos_t < 0.999999) {
            const double sin_half = std::sqrt(std::max(0.5 * (1. - cos_t), 0.));
            if (sin_half < 0.999999)
                lim = std::min(lim, q.accel * q.jd * sin_half / (1. - sin_half));
            else
                lim = 0.;
        }
        junction[k] = lim;
    }
    // Look-ahead: backward then forward, each move limited by what it can reach over its length.
    for (size_t k = n; k-- > 0;)
        junction[k] = std::min(junction[k], junction[k + 1] + 2. * moves[k].accel * moves[k].len);
    for (size_t k = 0; k < n; ++k)
        junction[k + 1] = std::min(junction[k + 1], junction[k] + 2. * moves[k].accel * moves[k].len);
    double t = 0.;
    for (size_t k = 0; k < n; ++k) {
        const Move  &m  = moves[k];
        const double v0 = junction[k], v1 = junction[k + 1], A = m.accel;
        // Peak speed reachable between entry and exit, capped at the move's own speed.
        // Peak speed: Klipper keeps part of every move at cruise (minimum_cruise_ratio), so it accelerates less far.
        const double peak2 = std::min({m.v2, (2. * A * m.len + v0 + v1) / 2., (v0 + v1) / 2. + A * (1. - m.mcr) * m.len});
        const double vp = std::sqrt(peak2), a0 = std::sqrt(v0), a1 = std::sqrt(v1);
        const double d_acc = (peak2 - v0) / (2. * A), d_dec = (peak2 - v1) / (2. * A);
        const double cruise = std::max(m.len - d_acc - d_dec, 0.);
        t += (vp - a0) / A + (vp - a1) / A + (vp > 0. ? cruise / vp : 0.);
    }
    return t;
}


} // namespace revo
