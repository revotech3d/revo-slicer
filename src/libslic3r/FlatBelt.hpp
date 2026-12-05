#pragma once

#include <functional>
#include <string>
#include <vector>

#include "BoundingBox.hpp"

namespace Slic3r {

class Layer;
class PrintConfig;
class PrintObject;
class DynamicPrintConfig;

// Revo flat belt, Long parts mode: a part longer than the bed is printed in segments.
//
// The part's layers are cut along the segment boundaries while slicing (cut_long_parts_layers), so
// every segment's piece of a layer has closed walls along the seam. Its G-code is generated as
// usual, the whole length at once, and replayed once per segment: the paths inside the segment's
// band along Y, shifted back onto the bed by the distance the belt has advanced so far. Between
// segments the gantry lifts and the belt advance G-code runs.
//
// The band boundary between two segments recedes towards the front with every layer, so
// the previous segment ends in a seam the next one lays its layers onto:
//   - Slope: by z / tan(alpha), where tan(alpha) follows from the toolhead clearance
//     (how far the nozzle reaches below the toolhead over how far the toolhead reaches
//     forward), so the toolhead never touches the finished segment;
//   - Steps: by one step length per layer, a lap joint that is strongest for low parts and
//     always clear of the toolhead once a step is longer than the toolhead front.
//   - V-steps: steps whose boundary is not a straight line across the part but a row of V
//     teeth (flat_belt_tooth_width wide, flat_belt_tooth_depth deep), shifted by
//     flat_belt_tooth_shift of a tooth on every layer, so the segments interlock in X/Y too and
//     the weak points of neighbouring layers never lie on top of each other. The toolhead clears
//     the finished segment while a step minus the tooth depth is longer than its front.
namespace FlatBelt {

// Share of the toolhead clearance a part may use: room for a warped edge.
constexpr double CLEARANCE_SAFETY = 0.8;


struct LongPartsPlan
{
    bool   steps     = false; // Steps or V-steps seam, otherwise Slope
    bool   vsteps    = false; // V-steps: the step boundary is a row of V teeth across the part
    double tooth_width = 0.;  // V-steps, along X, mm
    double tooth_depth = 0.;  // V-steps, along Y, mm
    double tooth_shift = 0.;  // V-steps, phase shift per layer, fraction of a tooth
    double tan_alpha = 0.;    // Slope seam
    double step      = 0.;    // Steps seam, per layer
    double seam      = 0.;    // seam length along Y, mm
    double advance   = 0.;    // belt advance between segments, mm
    double bed_y_min = 0.;    // front edge of the print zone, mm; the zone ends at the back margin of the bed
    double x_origin  = 0.;    // V-steps: X the teeth are measured from (the part's left edge), mm
    bool   cloth     = false; // Endless cloth: no cut in the layers, so no walls along the seam
    double overlap   = 0.;    // Endless cloth: the lines of a segment run this far into the previous one, mm
    double cell      = 0.;    // Endless cloth: period of the infill along Y the advance is a multiple of, 0 = unknown
};

// Number of segments for a part of the given length along Y.
size_t long_parts_segments(const LongPartsPlan &plan, double length);

// Y of the boundary between segments j - 1 and j on a layer (0 based) at height z, for a part whose front
// is at y_front. V-steps: this is the tooth tips; the boundary reaches back by tooth_offset() from it.
double long_parts_boundary(const LongPartsPlan &plan, double y_front, size_t j, size_t layer_idx, double z);

// Cuts every layer of the part along the segment boundaries (steps, V teeth or slope), so each segment's piece
// of a layer is its own island: the perimeters close along the seam, one outline around the steps or teeth,
// and the G-code replay finds every path inside one segment instead of cutting paths at the seam into
// short pieces with a retraction each. part: the part's extent in the layers' frame.
void cut_long_parts_layers(const LongPartsPlan &plan, const BoundingBoxf &part, const std::vector<Slic3r::Layer*> &layers);

// Plans the seam and the belt advance for a part of the given height and layer count.
// Throws a SlicingError when the seam does not fit the bed.
LongPartsPlan plan_long_parts(const PrintConfig &config, double part_height, size_t layer_count);

// Endless cloth: a flat mat or mesh repeated as one continuous strip. The layers are not cut, so no walls
// close the seam: the replay clips the paths at the boundary and every segment's lines run on into the
// previous one by flat_belt_cloth_overlap. The boundary still recedes by flat_belt_cloth_step per layer (a lap
// joint, one infill cell when Auto, and the nozzle never meets a higher layer of the finished segment); the toolhead body passes over
// the part, which must be lower than flat_belt_head_clearance_z. The belt advances by whole infill cells
// (cell, the period of the sparse infill along Y), so the repeated segment continues the pattern line for
// line. line_width: the sparse infill extrusion width, mm. part_length: the model's length along Y; the segment
// shrinks so the model holds the first segment and one to repeat, so a short piece of the mat is enough.
LongPartsPlan plan_cloth(const PrintConfig &config, double part_height, size_t layer_count, double cell, double line_width,
                         double part_length = 0.);

// Endless cloth: the shortest model length along Y that plan_cloth() accepts for this joint (two of the shortest
// segments and the seam), in whole mm; -1 when the joint alone leaves no room on the bed. Lets the setup check
// offer to lengthen the model before slicing.
double cloth_min_length(const PrintConfig &config, size_t layer_count, double cell, double line_width);

// Period along Y of a straight-line sparse infill: line spacing over density (Grid: two directions, half the
// density each), times sqrt(2) when the lines run at 45 degrees. 0 when the pattern is not periodic in Y this
// simple way (curved or triangular patterns, other angles, a rotation template).
double infill_cell_y(int pattern, double density_percent, int multiline, double spacing, double angle_deg,
                     bool rotation_template);

// Endless cloth prints only the sparse infill patterns whose cell along Y infill_cell_y() knows.
bool cloth_pattern(int pattern);

// Makes a print config fit for Endless cloth: an infill the mode cannot repeat seamlessly becomes Grid, an
// angle other than a multiple of 45 degrees becomes 0, a rotation template is cleared. True if it changed.
bool fit_for_cloth(DynamicPrintConfig &config);

// The sliced object's infill cell along Y (infill_cell_y with its first region and the sparse infill flow of a
// middle layer) and the sparse infill line width, mm.
double object_cell_y(const PrintObject &object, double *line_width = nullptr);

// Turns the layers' G-code (relative E, no arcs) into the segmented print.
// advance_gcode is the processed belt advance G-code. part: the part's extent in G-code coordinates, the same
// outline cut_long_parts_layers() used, so the replay's boundaries fall in the cuts.
std::string segment_long_parts(const std::string   &layers_gcode,
                               const LongPartsPlan &plan,
                               const PrintConfig   &config,
                               double               part_height,
                               const BoundingBoxf  &part,
                               const std::string   &advance_gcode);

// Plates mode: the whole plate (relative E, no arcs) written once and repeated by Klipper's [sdcard_loop],
// the belt moving each printed plate forward by its depth plus flat_belt_object_gap. FLAT_BELT_INFO passes
// flat_belt_copies (0 = until stopped) to the printer as the target, which can be changed while printing;
// FLAT_BELT_UNIT_DONE after each plate ends the loop when the target is reached.
// advance_gcode returns the processed belt advance G-code for a distance in mm.
std::string repeat_plates(const std::string                         &layers_gcode,
                          const PrintConfig                         &config,
                          double                                     plate_height,
                          const std::function<std::string(double)>  &advance_gcode);

} // namespace FlatBelt
} // namespace Slic3r
