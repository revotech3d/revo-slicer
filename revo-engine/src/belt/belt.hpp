// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
#pragma once

#include <functional>
#include <string>

#include "../gcode.hpp"

namespace revo {
namespace belt {

struct LongPartsPlan
{
    bool   steps     = false; // Steps or V-steps seam, otherwise Slope
    bool   vsteps    = false; // V-steps: the step boundary is a row of V teeth across the part
    double tooth_width = 0.;  // V-steps, along X, mm
    double tooth_depth = 0.;  // V-steps, along Y, mm
    double tooth_shift = 0.;  // V-steps, phase shift per layer, fraction of a tooth
    double tan_alpha = 0.;    // Slope seam
    double step_height = 0.;  // Steps seam: one step covers this much height, 0 = one layer
    double step      = 0.;    // Steps seam, per layer
    double seam      = 0.;    // seam length along Y, mm
    double advance   = 0.;    // belt advance between segments, mm
    double bed_y_min = 0.;    // front edge of the print zone, mm; the zone ends at the back margin of the bed
    double x_shift   = 0.;    // added to every X: centres the part across the belt
    double x_origin  = 0.;    // V-steps: X the teeth are measured from (the part's left edge), mm
    bool   cloth     = false; // Endless cloth: no cut in the layers, so no walls along the seam
    double overlap   = 0.;    // Endless cloth: the lines of a segment run this far into the previous one, mm
    double cell      = 0.;    // Endless cloth: period of the infill along Y the advance is a multiple of, 0 = unknown
};

struct Part
{
    bool   defined = false;
    double y_min = 0., y_max = 0.;
};

size_t      long_parts_segments(const LongPartsPlan &plan, double length);
double      long_parts_boundary(const LongPartsPlan &plan, double y_front, size_t j, size_t layer_idx, double z);
std::string segment_long_parts(const std::string &layers_gcode, const LongPartsPlan &plan, const Settings &config,
                               double part_height, const Part &part, const std::string &advance_gcode);
std::string repeat_plates(const std::string &layers_gcode, const Settings &config, double plate_height,
                          const std::function<std::string(double)> &advance_gcode);

// Finds the slicer's belt block in the G-code and replaces it with the replayed print. False when there is none.
bool process(std::string &gcode, const Settings &config);

} // namespace belt
} // namespace revo
