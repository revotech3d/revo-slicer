// [r]evo engine – command line: revo-engine <file.gcode>
// Changes the G-code in place, as a post-processing step of [r]evo Slicer. Exit code 0 on success.
// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "arrange/arrange.hpp"
#include "belt/belt.hpp"
#include "licence.hpp"
#include "gcode.hpp"
#include "module.hpp"
#include "nonplanar/field.hpp"

#ifndef REVO_ENGINE_VERSION
#define REVO_ENGINE_VERSION "0.9.11"
#endif

using namespace revo;

// Net filament pushed by a G-code, in mm.
static double extruded_mm(const std::string &g)
{
    Position pos;
    double   e = 0.;
    for (size_t a = 0; a < g.size();) {
        size_t b = g.find('\n', a);
        if (b == std::string::npos)
            b = g.size();
        const Line l = Line::parse(g.substr(a, b - a));
        a = b + 1;
        if (l.cmd == "G0" || l.cmd == "G1" || l.cmd == "G2" || l.cmd == "G3")
            e += pos.de(l);
        pos.apply(l);
    }
    return e;
}

static double parse_duration(const std::string &s)
{
    double t = 0., v = 0.;
    for (const char *p = s.c_str(); *p;) {
        char *end = nullptr;
        v         = std::strtod(p, &end);
        if (end == p) { ++p; continue; }
        p = end;
        switch (*p) {
        case 'd': t += v * 86400.; break;
        case 'h': t += v * 3600.; break;
        case 'm': t += v * 60.; break;
        case 's': t += v; break;
        default: continue;
        }
        ++p;
    }
    return t;
}

static std::string format_duration(double t)
{
    long s = std::lround(t);
    const long d = s / 86400, h = s / 3600 % 24, m = s / 60 % 60;
    s %= 60;
    char buf[48];
    if (d) std::snprintf(buf, sizeof(buf), "%ldd %ldh %ldm %lds", d, h, m, s);
    else if (h) std::snprintf(buf, sizeof(buf), "%ldh %ldm %lds", h, m, s);
    else if (m) std::snprintf(buf, sizeof(buf), "%ldm %lds", m, s);
    else std::snprintf(buf, sizeof(buf), "%lds", s);
    return buf;
}

// The slicer's own time and filament figures (read by printer hosts) describe the file before the modules: scale them
// by what the modules changed, on the same model before and after.
static void rewrite_estimates(std::string &tail, double time_ratio, double filament_ratio)
{
    size_t a = 0;
    while (a < tail.size()) {
        size_t b = tail.find('\n', a);
        if (b == std::string::npos)
            b = tail.size();
        std::string line = tail.substr(a, b - a);
        const size_t eq  = line.find(" = ");
        std::string  repl;
        if (eq != std::string::npos) {
            const std::string key = line.substr(0, eq), val = line.substr(eq + 3);
            if (key == "; estimated printing time (normal mode)" || key == "; estimated printing time (silent mode)")
                repl = key + " = " + format_duration(parse_duration(val) * time_ratio);
            else if (key.rfind("; filament used [", 0) == 0 || key.rfind("; total filament used [", 0) == 0 ||
                     key == "; filament cost" || key == "; total filament cost") {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%.2f", std::atof(val.c_str()) * filament_ratio);
                repl = key + " = " + buf;
            }
        }
        if (!repl.empty()) {
            tail.replace(a, b - a, repl);
            b = a + repl.size();
        }
        a = b + 1;
    }
}

// Errors are a code the slicer words: "empty", "conical_room <layer height>", "top_close <z base>".
// Request: "revo-nonplanar-request 1", a params line, then every part as "part <vertices> <triangles>" followed by
// its vertices (x y z) and triangles (a b c). The field, or one line "error: <message>", goes to `out_path`.
static int nonplanar_field_cli(const char *in_path, const char *out_path)
{
    std::ifstream in(in_path, std::ios::binary);
    std::string   tag;
    int           version = 0;
    in >> tag >> version;
    if (tag != "revo-nonplanar-request" || version != 1) {
        std::cerr << "RevoEngine: not a non-planar request\n";
        return 1;
    }
    nonplanar::Params p;
    int               lean = 0;
    std::string       word;
    in >> word >> p.max_angle_deg >> p.z_base >> p.layer_height >> p.cell >> p.min_thickness >> p.max_thickness >> p.gap_width >>
        p.conical_angle >> p.conical_offset.x >> p.conical_offset.y >> p.conical_ring >> lean;
    p.overhang_lean = lean != 0;
    std::vector<nonplanar::Mesh> parts;
    size_t nv = 0, nt = 0;
    while (in >> word >> nv >> nt && word == "part") {
        nonplanar::Mesh m;
        m.vertices.resize(nv);
        m.indices.resize(nt);
        for (auto &v : m.vertices)
            in >> v.x >> v.y >> v.z;
        for (auto &t : m.indices)
            in >> t[0] >> t[1] >> t[2];
        parts.push_back(std::move(m));
    }
    std::string error;
    const auto  field = nonplanar::Field::build(parts, p, error);
    std::ofstream out(out_path, std::ios::binary);
    if (!field) {
        out << "error: " << error << "\n";
        return 3;
    }
    out << field->save();
    return out ? 0 : 1;
}

// Runs one module over every layer (from ;LAYER_CHANGE to the next, up to the config block), as the main pass does.
static std::string process_layers(const std::string &gcode, revo::Module &m)
{
    const std::string tag = ";LAYER_CHANGE";
    std::vector<size_t> cuts;
    for (size_t p = gcode.find(tag); p != std::string::npos; p = gcode.find(tag, p + tag.size()))
        if (p == 0 || gcode[p - 1] == '\n')
            cuts.push_back(p);
    if (cuts.empty())
        return gcode;
    size_t tail = gcode.find("; CONFIG_BLOCK_START");
    if (tail == std::string::npos || tail < cuts.back())
        tail = gcode.size();
    std::string out = gcode.substr(0, cuts.front());
    for (size_t i = 0; i < cuts.size(); ++i) {
        const size_t end   = i + 1 < cuts.size() ? cuts[i + 1] : tail;
        std::string  layer = gcode.substr(cuts[i], end - cuts[i]);
        size_t       breaks = 0;
        while (!layer.empty() && layer.back() == '\n') {
            layer.pop_back();
            ++breaks;
        }
        layer = m.process_layer(std::move(layer));
        if (!layer.empty() && layer.back() == '\n')
            layer.pop_back();
        out += layer;
        out.append(breaks, '\n');
    }
    return out + gcode.substr(tail);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::cerr << "usage: revo-engine <file.gcode>\n";
        return 2;
    }
    const std::string arg = argv[1];
    if (arg != "--version") {
        std::string dir = argv[0];
        const size_t slash = dir.find_last_of("/\\");
        dir = slash == std::string::npos ? std::string(".") : dir.substr(0, slash);
        const Licence lic = check_licence(dir);
        if (!lic.ok) {
            std::cerr << "RevoEngine: " << lic.message << "\n";
            return 5;
        }
    }
    if (arg == "--nonplanar-field") {
        // revo-engine --nonplanar-field <request> <field>: the slicer asks for the height field of an object.
        if (argc < 4) {
            std::cerr << "usage: revo-engine --nonplanar-field <request> <field>\n";
            return 2;
        }
        return nonplanar_field_cli(argv[2], argv[3]);
    }
    if (arg == "--arrange") {
        // revo-engine --arrange <request> <result>: positions for the parts on the bed.
        if (argc < 4) {
            std::cerr << "usage: revo-engine --arrange <request> <result>\n";
            return 2;
        }
        return arrange::cli(argv[2], argv[3]);
    }
    if (arg == "--version") {
        std::cout << "revo-engine " << REVO_ENGINE_VERSION << "\n";
        return 0;
    }
    std::string gcode;
    {
        std::ifstream in(arg, std::ios::binary);
        if (!in) {
            std::cerr << "revo-engine: cannot read " << arg << "\n";
            return 1;
        }
        gcode.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    // The slicer runs the engine on the preview's file and again on export of that same file: once is enough.
    if (gcode.find("\n; revo_engine_time_before = ") != std::string::npos)
        return 0;
    const Settings settings = Settings::from_gcode(gcode);
    // Non-planar layers are curved in the object's own frame, so on a Belt replay (Long parts, Endless cloth, Plates)
    // they are curved first, before the replay moves the layers along the belt.
    std::unique_ptr<Module> nonplanar;
    {
        std::string error;
        nonplanar = make_nonplanar(settings, gcode, error);
        if (!error.empty()) {
            std::cerr << "RevoEngine: " << error << "\n";
            return 1;
        }
        if (!nonplanar->enabled())
            nonplanar.reset();
    }
    const bool nonplanar_first = nonplanar && gcode.find("; REVO_BELT_START\n") != std::string::npos;
    if (nonplanar_first)
        gcode = process_layers(gcode, *nonplanar);
    // REVO_ENGINE_PREVIEW: the slicer shows the Belt part whole along the belt, before the replay cuts it into segments
    // printed one after another on the same bed area (<file>.revo-preview, read and removed by the slicer).
    if (std::getenv("REVO_ENGINE_PREVIEW") && gcode.find("; REVO_BELT_START\n") != std::string::npos) {
        std::ofstream preview(arg + ".revo-preview", std::ios::binary);
        preview << gcode;
    }
    bool           belt     = false;
    try {
        belt = belt::process(gcode, settings);
    } catch (const std::exception &ex) {
        std::cerr << "RevoEngine: " << ex.what() << "\n";
        return 1;
    }
    const bool     zones    = gcode.find(";ZONE_TEMP:") != std::string::npos;

    std::vector<std::unique_ptr<Module>> modules;
    // A Belt replay (Plates, Long parts, Endless cloth) puts belt advances and the plate loop between the layers'
    // paths. Modules that move, join or reshape paths could carry a path across an advance, so after a replay only
    // the ones that change speed, fan and temperature run.
    auto paths = [belt](std::unique_ptr<Module> m) { return belt ? nullptr : std::move(m); };
    auto add   = [&modules](std::unique_ptr<Module> m) { if (m && m->enabled()) modules.push_back(std::move(m)); };
    add(paths(make_order(settings)));
    add(paths(make_travel(settings)));
    add(paths(make_link(settings)));
    add(paths(make_ramp(settings)));
    add(paths(make_glide(settings)));
    add(paths(make_flow_move(settings)));
    if (nonplanar && !nonplanar_first)
        modules.push_back(std::move(nonplanar));
    if (auto m = make_strength(settings); m->enabled())
        modules.push_back(std::move(m));
    if (auto m = make_adaptive_temperature(settings, zones); m->enabled())
        modules.push_back(std::move(m));
    if (auto m = make_motor_resonance(settings); m->enabled())
        modules.push_back(std::move(m));
    add(paths(make_smooth(settings)));
    add(make_flow_limit(settings)); // speed only: safe across belt advances
    add(paths(make_arc(settings)));
    add(make_live(settings)); // markers and equal pieces of straight moves: safe across belt advances
    if (modules.empty() && !belt)
        return 0; // nothing to do: the file stays as sliced

    // Layers: from each ;LAYER_CHANGE to the next one; the tail (end G-code, config block) after the last layer's
    // end marker is copied unchanged. Before the first layer: start G-code, left alone.
    const std::string tag = ";LAYER_CHANGE";
    std::vector<size_t> cuts;
    for (size_t p = gcode.find(tag); p != std::string::npos; p = gcode.find(tag, p + tag.size()))
        if (p == 0 || gcode[p - 1] == '\n')
            cuts.push_back(p);
    if (cuts.empty())
        cuts.push_back(gcode.size()); // no layers: only the belt replay changed the file
    size_t tail = gcode.find("; CONFIG_BLOCK_START");
    if (tail == std::string::npos || tail < cuts.back())
        tail = gcode.size();
    // The end G-code is part of the last layer here, as in the slicer's own filters.
    std::string out;
    out.reserve(gcode.size() + gcode.size() / 20);
    out += gcode.substr(0, cuts.front());
    for (size_t i = 0; i < cuts.size(); ++i) {
        const size_t end = i + 1 < cuts.size() ? cuts[i + 1] : tail;
        std::string  layer = gcode.substr(cuts[i], end - cuts[i]);
        // Modules get whole lines without the final line break and return every line ending with one.
        size_t breaks = 0;
        while (!layer.empty() && layer.back() == '\n') {
            layer.pop_back();
            ++breaks;
        }
        for (auto &m : modules) {
            layer = m->process_layer(std::move(layer));
            if (!layer.empty() && layer.back() == '\n')
                layer.pop_back();
        }
        out += layer;
        out.append(breaks, '\n');
    }
    const double before = estimate_seconds(gcode.substr(0, tail)), after = estimate_seconds(out);
    {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "; revo_engine_time_before = %.0f\n; revo_engine_time_after = %.0f\n", before, after);
        out += buf;
        if (nonplanar)
            modules.push_back(std::move(nonplanar)); // curved before the replay: only its figures and summary below
        for (auto &m : modules)
            for (const auto &[k, v] : m->values()) {
                std::snprintf(buf, sizeof(buf), "; revo_engine_%s = %.0f\n", k.c_str(), v);
                out += buf;
            }
    }
    {
        std::string  rest = gcode.substr(tail);
        const double e0 = extruded_mm(gcode.substr(0, tail)), e1 = extruded_mm(out);
        rewrite_estimates(rest, before > 0. ? after / before : 1., e0 > 0. ? e1 / e0 : 1.);
        out += rest;
    }

    const std::string tmp = arg + ".revo";
    {
        std::ofstream o(tmp, std::ios::binary);
        if (!(o << out)) {
            std::cerr << "revo-engine: cannot write " << tmp << "\n";
            return 1;
        }
    }
    std::remove(arg.c_str());
    if (std::rename(tmp.c_str(), arg.c_str()) != 0) {
        std::cerr << "revo-engine: cannot replace " << arg << "\n";
        return 1;
    }
    std::fprintf(stderr, "RevoEngine: %.0f min -> %.0f min (%+.1f%%)\n", before / 60., after / 60.,
                 before > 0. ? 100. * (after - before) / before : 0.);
    for (auto &m : modules)
        if (const std::string s = m->summary(); !s.empty())
            std::cerr << m->name() << ": " << s << "\n";
    return 0;
}
