// [r]evo engine – G-code reading and the print settings the slicer writes into the G-code.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
#pragma once

#include <map>
#include <string>
#include <vector>

#include <cmath>

namespace revo {

// Length of (a, b). std::hypot guards against overflow at a large cost; G-code lengths never come close.
inline double len2(double a, double b) { return std::sqrt(a * a + b * b); }


// One G-code line split into its command and its letter parameters. The raw text is kept, so a line nobody changes
// is written back byte for byte.
struct Line
{
    std::string raw;
    std::string cmd;                 // "G1", "M104", "SET_VELOCITY_LIMIT", "" for a comment or an empty line
    std::map<char, double> params;   // letter parameters of G and M commands

    bool   has(char c) const { return params.count(c) != 0; }
    double get(char c, double fallback = 0.) const
    {
        auto it = params.find(c);
        return it == params.end() ? fallback : it->second;
    }
    static Line parse(const std::string &raw);
};

// Position of the toolhead while reading, in the units and modes the G-code sets.
struct Position
{
    double x = 0., y = 0., z = 0., e = 0., f = 0.;
    bool   relative_xyz = false, relative_e = false;

    // Distances a move travels from this position; does not update it.
    double dx(const Line &l) const { return l.has('X') ? (relative_xyz ? l.get('X') : l.get('X') - x) : 0.; }
    double dy(const Line &l) const { return l.has('Y') ? (relative_xyz ? l.get('Y') : l.get('Y') - y) : 0.; }
    double dz(const Line &l) const { return l.has('Z') ? (relative_xyz ? l.get('Z') : l.get('Z') - z) : 0.; }
    double de(const Line &l) const { return l.has('E') ? (relative_e ? l.get('E') : l.get('E') - e) : 0.; }
    // Takes the effect of a line: positions, feed rate, G90/G91, M82/M83, G92.
    void apply(const Line &l);
};

// "; key = value" lines between CONFIG_BLOCK_START and CONFIG_BLOCK_END.
class Settings
{
public:
    static Settings from_gcode(const std::string &gcode);
    bool                     has(const std::string &key) const { return m_values.count(key) != 0; }
    std::string              str(const std::string &key, const std::string &fallback = {}) const;
    // Value i of a list ("1.75,1.75"); the last one when the list is shorter; `fallback` for a missing or nil value.
    double                   num(const std::string &key, size_t i = 0, double fallback = 0.) const;
    std::vector<std::string> strings(const std::string &key) const; // "a";"b" or a,b
    size_t                   count(const std::string &key) const { return strings(key).size(); }

private:
    std::map<std::string, std::string> m_values;
};

// Rough print time of a G-code, with each move's own acceleration.
double estimate_seconds(const std::string &g, double square_corner_velocity = 5.);

} // namespace revo
