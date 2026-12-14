// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "gcode.hpp"

namespace revo {

// One processing step. The engine splits the G-code at ;LAYER_CHANGE and hands every layer, in print order, to each
// enabled module in turn; the part before the first layer (start G-code) and the config block are left alone.
class Module
{
public:
    virtual ~Module() = default;
    virtual const char *name() const = 0;
    virtual bool        enabled() const = 0;
    virtual std::string process_layer(std::string gcode) = 0;
    // A line for the log after the whole file, empty for none.
    virtual std::string summary() const { return {}; }
    // Figures the slicer shows after slicing, written as "; revo_engine_<key> = <value>" at the end of the G-code.
    virtual std::vector<std::pair<std::string, double>> values() const { return {}; }
};

std::unique_ptr<Module> make_adaptive_temperature(const Settings &s, bool zones);
std::unique_ptr<Module> make_motor_resonance(const Settings &s);
std::unique_ptr<Module> make_travel(const Settings &s);
std::unique_ptr<Module> make_order(const Settings &s);
std::unique_ptr<Module> make_strength(const Settings &s);
std::unique_ptr<Module> make_ramp(const Settings &s);
std::unique_ptr<Module> make_link(const Settings &s);
// Travels that take off and land along the paths, and a Z-hop fitted to the risk; before flow_move.
std::unique_ptr<Module> make_glide(const Settings &s);
std::unique_ptr<Module> make_flow_move(const Settings &s);
// G2/G3 arcs from straight runs that follow a circle; last in the pipeline.
// Chamfered hidden corners and steady speeds on infill and inner walls.
std::unique_ptr<Module> make_smooth(const Settings &s);
// Extrusions held at the filament's maximum volumetric speed; after every module that changes speed or flow.
std::unique_ptr<Module> make_flow_limit(const Settings &s);
std::unique_ptr<Module> make_arc(const Settings &s);
// _REVO_LAYER / _REVO_TYPE markers for live control in Revo OS, long moves split; last in the pipeline.
std::unique_ptr<Module> make_live(const Settings &s);
// Non-planar layers, from the height field the G-code header names; `error` when it cannot be read.
std::unique_ptr<Module> make_nonplanar(const Settings &s, const std::string &gcode, std::string &error);

} // namespace revo
