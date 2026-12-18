#include "FlatBelt.hpp"

#include "BoundingBox.hpp"
#include "ClipperUtils.hpp"
#include "Exception.hpp"
#include "Layer.hpp"
#include "I18N.hpp"
#include "Print.hpp"
#include "PrintConfig.hpp"
#include "format.hpp"
#include "libslic3r.h"

#include <algorithm>
#include <functional>
#include <cmath>
#include <cstdio>
#include <limits>
#include <iomanip>
#include <sstream>
#include <vector>

namespace Slic3r {
namespace FlatBelt {

// Kept clear at the front and back edge of the bed.
static constexpr double BED_MARGIN = 5.;
// The toolhead clearance is used at 80 %, so a slightly bigger toolhead than measured still clears.
// CLEARANCE_SAFETY is declared in FlatBelt.hpp.
static constexpr double TRAVEL_HOP = 0.4;

LongPartsPlan plan_long_parts(const PrintConfig &config, double part_height, size_t layer_count, double part_length)
{
    LongPartsPlan plan;
    const BoundingBoxf bed(config.printable_area.values);
    plan.bed_y_min = bed.min.y() + BED_MARGIN;
    const double window = bed.size().y() - 2. * BED_MARGIN;

    plan.tan_alpha = config.flat_belt_slope_angle.value > 0. ?
        std::tan(config.flat_belt_slope_angle.value * PI / 180.) :
        CLEARANCE_SAFETY * config.flat_belt_head_clearance_z.value / config.flat_belt_head_clearance_y.value;
    plan.step      = config.flat_belt_step_length.value;
    const double slope_seam = part_height / plan.tan_alpha;
    double steps_seam = double(layer_count) * plan.step;
    // A tall part has too many layers for a step each. Then one step covers as many layers as stay under the
    // toolhead: material up to that height next to the nozzle cannot touch it, so the joint stays stepped.
    const double block = CLEARANCE_SAFETY * config.flat_belt_head_clearance_z.value;
    const double block_seam = std::ceil(part_height / block - 1e-6) * plan.step;
    auto use_blocks = [&]() {
        if (steps_seam > 0.5 * window && block_seam < steps_seam) {
            plan.step_height = block;
            steps_seam       = block_seam;
        }
    };

    switch (config.flat_belt_seam.value) {
    case FlatBeltSeam::Steps: plan.steps = true; use_blocks(); break;
    case FlatBeltSeam::VSteps:
        plan.steps       = plan.vsteps = true;
        plan.tooth_width = config.flat_belt_tooth_width.value;
        plan.tooth_depth = config.flat_belt_tooth_depth.value;
        plan.tooth_shift = config.flat_belt_tooth_shift.value;
        use_blocks();
        break;
    case FlatBeltSeam::Slope: plan.steps = false; break;
    // Steps are the stronger joint; take them when they leave at least half the bed to print on.
    default:
        use_blocks();
        plan.steps = steps_seam <= 0.5 * window;
        if (!plan.steps)
            plan.step_height = 0.;
        break;
    }
    if (plan.steps && plan.step < config.flat_belt_head_clearance_y.value)
        throw SlicingError(format(_u8L("The seam step (%1% mm) must be longer than the toolhead front (%2% mm)."),
                                  plan.step, config.flat_belt_head_clearance_y.value));
    // V teeth: the boundary reaches back by up to one tooth depth, so the toolhead in front of a tooth tip
    // is a step minus the depth away from the next, higher layer of the finished segment.
    if (plan.vsteps && plan.step - plan.tooth_depth < config.flat_belt_head_clearance_y.value)
        throw SlicingError(format(_u8L("V-steps seam: the step (%1% mm) minus the tooth depth (%2% mm) must be longer than "
                                       "the toolhead front (%3% mm). Use longer steps or shallower teeth."),
                                  plan.step, plan.tooth_depth, config.flat_belt_head_clearance_y.value));
    plan.seam    = plan.steps ? steps_seam + (plan.vsteps ? plan.tooth_depth : 0.) : slope_seam;
    plan.advance = window - plan.seam;
    if (plan.advance < 0.25 * window)
        throw SlicingError(format(_u8L("The seam is %1% mm long and leaves too little of the bed for each segment. "
                                       "Use shorter steps, a slope seam or a lower part."),
                                  std::lround(plan.seam)));
    // A shorter segment, when asked for, moves the warm part out in smaller, gentler steps.
    if (const double segment = config.flat_belt_segment_length.value; segment > 0.)
        plan.advance = std::min(plan.advance, std::max(segment, 10.));
    // Equal segments: as few as the bed allows, each the same length, so the last one is not a thin sliver.
    if (part_length > 0. && !config.flat_belt_endless.value) {
        const size_t n = long_parts_segments(plan, part_length);
        if (n > 1)
            plan.advance = std::min(plan.advance, (part_length - plan.seam) / double(n) + 1e-3);
    }
    // Print at the back of the bed: a segment spans the advance plus the seam, so with short segments the
    // part starts at Y max and the belt carries it slowly to the front, staying on the warm bed longer.
    plan.bed_y_min += window - (plan.advance + plan.seam);
    return plan;
}

// A wide lap joint: one infill cell per layer (at least 5 mm) unless set, never shorter than two lines and
// always longer than the overlap, so a segment's lines never reach under a higher layer of the previous one.
static double cloth_step(const PrintConfig &config, double cell, double line_width)
{
    const double overlap = std::max(0., config.flat_belt_cloth_overlap.value);
    const double step    = config.flat_belt_cloth_step.value > 0. ? config.flat_belt_cloth_step.value : std::max(cell, 5.);
    return std::max({step, 2. * line_width, overlap + line_width});
}

// The shortest segment: 10 mm, rounded up to whole infill cells.
static double cloth_min_advance(double cell)
{
    return cell > 0. ? std::ceil(std::max(10., cell) / cell - 1e-9) * cell : 10.;
}

double cloth_min_length(const PrintConfig &config, size_t layer_count, double cell, double line_width)
{
    const double window = BoundingBoxf(config.printable_area.values).size().y() - 2. * BED_MARGIN;
    const double seam   = double(layer_count) * cloth_step(config, cell, line_width) + std::max(0., config.flat_belt_cloth_overlap.value);
    const double min_advance = cloth_min_advance(cell);
    if (window - seam < min_advance)
        return -1.;
    return std::ceil(2. * min_advance + seam + 1.);
}

LongPartsPlan plan_cloth(const PrintConfig &config, double part_height, size_t layer_count, double cell, double line_width,
                         double part_length)
{
    LongPartsPlan plan;
    const BoundingBoxf bed(config.printable_area.values);
    plan.bed_y_min = bed.min.y() + BED_MARGIN;
    const double window = bed.size().y() - 2. * BED_MARGIN;
    const double clearance = CLEARANCE_SAFETY * config.flat_belt_head_clearance_z.value;
    if (part_height > clearance)
        throw SlicingError(format(_u8L("Too thick for Endless cloth: the part is %1% mm high and the toolhead clears %2% mm. "
                                       "Scale the part to %2% mm high, or use Long parts for thicker parts."),
                                  std::round(part_height * 10.) / 10., std::round(clearance * 10.) / 10.));
    plan.cloth   = true;
    plan.steps   = true;
    plan.cell    = cell;
    plan.overlap = std::max(0., config.flat_belt_cloth_overlap.value);
    plan.step    = cloth_step(config, cell, line_width);
    plan.seam    = double(layer_count) * plan.step + plan.overlap;
    double advance = window - plan.seam;
    if (const double segment = config.flat_belt_segment_length.value; segment > 0.)
        advance = std::min(advance, std::max(segment, 10.));
    // Endless repeats the model's second segment: the model has to hold two segments and the seam (and a little
    // more, so the second one does not reach its back end).
    if (part_length > 0.)
        advance = std::min(advance, 0.5 * (part_length - plan.seam - 1.));
    if (cell > 0.)
        advance = std::floor(advance / cell + 1e-9) * cell;
    // The shortest segment: 10 mm, rounded up to whole infill cells. The model must hold two of them and the seam,
    // so a model of exactly the length the message asks for passes (the rounding down above cannot fail it).
    const double min_advance = cloth_min_advance(cell);
    if (advance < min_advance - 1e-9) {
        const double need = std::ceil(2. * min_advance + plan.seam + 1.);
        if (window - plan.seam < min_advance)
            // TRN Endless cloth. %1%: seam length in mm, %2%: number of layers.
            throw SlicingError(format(_u8L("Endless cloth: the joint between segments is %1% mm long (%2% layers) and leaves no room "
                                           "on the bed. Make the cloth thinner or use a larger layer height, or set a shorter "
                                           "Cloth step."),
                                      std::lround(plan.seam), layer_count));
        // TRN Endless cloth. %1%: model length now, %2%: length needed, both in mm.
        throw SlicingError(format(_u8L("Endless cloth needs a longer model: it is %1% mm along the belt and needs at least %2% mm "
                                       "for this infill. Scale the model along Y to %2% mm, or make it longer in CAD."),
                                  std::lround(part_length), need));
    }
    plan.advance = advance;
    plan.bed_y_min += window - (plan.advance + plan.seam);
    return plan;
}

double infill_cell_y(int pattern, double density_percent, int multiline, double spacing, double angle_deg, bool rotation_template)
{
    const double density = density_percent / 100.;
    if (density <= 0. || density >= 1. || spacing <= 0. || rotation_template)
        return 0.;
    double lines;
    switch (InfillPattern(pattern)) {
    case ipRectilinear:
    case ipAlignedRectilinear:
    case ipZigZag: lines = spacing / density; break;              // one direction per layer, turned 90 degrees every layer
    case ipGrid:   lines = 2. * spacing * std::max(1, multiline) / density; break; // two directions, half the density each
    default:       return 0.;
    }
    const double a = std::fmod(std::fabs(angle_deg), 90.);
    if (std::fabs(a) < 1e-6 || std::fabs(a - 90.) < 1e-6)
        return lines;                 // lines along X and along Y: the X ones repeat every line spacing
    if (std::fabs(a - 45.) < 1e-6)
        return lines * std::sqrt(2.); // diagonal lines cross the Y axis every spacing * sqrt(2)
    return 0.;
}

bool cloth_pattern(int pattern)
{
    switch (InfillPattern(pattern)) {
    case ipRectilinear:
    case ipAlignedRectilinear:
    case ipZigZag:
    case ipGrid: return true;
    default: return false;
    }
}

bool fit_for_cloth(DynamicPrintConfig &config)
{
    bool changed = false;
    if (const auto *p = config.option<ConfigOptionEnum<InfillPattern>>("sparse_infill_pattern"); p && !cloth_pattern(int(p->value))) {
        config.set_key_value("sparse_infill_pattern", new ConfigOptionEnum<InfillPattern>(ipGrid));
        changed = true;
    }
    if (const auto *a = config.option<ConfigOptionFloat>("infill_direction"); a) {
        const double r = std::fmod(std::fabs(a->value), 45.);
        if (r > 1e-6 && 45. - r > 1e-6) {
            config.set_key_value("infill_direction", new ConfigOptionFloat(0.));
            changed = true;
        }
    }
    if (const auto *t = config.option<ConfigOptionString>("sparse_infill_rotate_template"); t && !t->value.empty()) {
        config.set_key_value("sparse_infill_rotate_template", new ConfigOptionString(""));
        changed = true;
    }
    return changed;
}

double object_cell_y(const PrintObject &object, double *line_width)
{
    if (object.layers().empty() || object.num_printing_regions() == 0)
        return 0.;
    const Slic3r::Layer &layer = *object.layers()[object.layers().size() / 2];
    if (layer.regions().empty())
        return 0.;
    const Flow                flow = layer.get_region(0)->flow(frInfill);
    const PrintRegionConfig  &rc   = object.printing_region(0).config();
    if (line_width)
        *line_width = flow.width();
    return infill_cell_y(int(rc.sparse_infill_pattern.value), rc.sparse_infill_density.value, rc.fill_multiline.value,
                         flow.spacing(), rc.infill_direction.value, !rc.sparse_infill_rotate_template.value.empty());
}

namespace {

// V-steps: how far the boundary reaches back (towards -Y) at x on a layer, 0 at the tooth tips and the
// tooth depth in the valleys; a triangle wave along X, shifted by tooth_shift of a tooth per layer.
double tooth_offset(const LongPartsPlan &plan, double x, size_t layer_idx)
{
    double phase = (x - plan.x_origin) / plan.tooth_width + double(layer_idx) * plan.tooth_shift;
    phase -= std::floor(phase);
    return plan.tooth_depth * (1. - std::abs(2. * phase - 1.));
}

} // namespace

size_t long_parts_segments(const LongPartsPlan &plan, double length)
{
    size_t n_seg = 1;
    while (double(n_seg) * plan.advance + plan.seam < length)
        ++n_seg;
    return n_seg;
}

double long_parts_boundary(const LongPartsPlan &plan, double y_front, size_t j, size_t layer_idx, double z)
{
    const double recede = !plan.steps ? z / plan.tan_alpha :
        plan.step_height > 0. ? std::floor(z / plan.step_height - 1e-6) * plan.step : double(layer_idx) * plan.step;
    return y_front + double(j) * plan.advance + plan.seam - recede;
}

void cut_long_parts_layers(const LongPartsPlan &plan, const BoundingBoxf &part, const std::vector<Slic3r::Layer*> &layers)
{
    const size_t n_seg = long_parts_segments(plan, part.size().y());
    if (n_seg < 2 || layers.empty())
        return;
    // A cut 0.05 mm wide keeps the pieces apart, so nothing merges them back into one island.
    const float  half_gap = float(scale_(0.025));
    const double x_a = part.min.x() - 1., x_b = part.max.x() + 1.;
    for (size_t li = 0; li < layers.size(); ++li) {
        Slic3r::Layer &layer = *layers[li];
        Polylines cuts;
        for (size_t j = 1; j < n_seg; ++j) {
            const double b = long_parts_boundary(plan, part.min.y(), j, li, layer.print_z);
            Polyline pl;
            auto add = [&](double x) { pl.points.emplace_back(scale_(x), scale_(b - (plan.vsteps ? tooth_offset(plan, x, li) : 0.))); };
            add(x_a);
            if (plan.vsteps) {
                // the tooth tips and valleys between the ends: phase crosses a multiple of 1/2
                const double s = double(li) * plan.tooth_shift;
                for (double n = std::floor(2. * ((x_a - plan.x_origin) / plan.tooth_width + s)) + 1.;; n += 1.) {
                    const double x = plan.x_origin + (n / 2. - s) * plan.tooth_width;
                    if (x >= x_b) break;
                    if (x > x_a) add(x);
                }
            }
            add(x_b);
            cuts.push_back(std::move(pl));
        }
        const Polygons gaps = offset(cuts, half_gap);
        for (LayerRegion *layerm : layer.regions()) {
            Surfaces out;
            for (const Surface &s : layerm->slices.surfaces)
                for (ExPolygon &e : diff_ex(s.expolygon, gaps))
                    out.emplace_back(s, std::move(e));
            layerm->slices.surfaces = std::move(out);
        }
        layer.lslices = diff_ex(layer.lslices, gaps);
    }
}

// The whole part (or plate) once, for RevoEngine to replay: the plan it was cut by, the advance G-code and the
// layers between markers. Without RevoEngine the file is not printable on the belt; the slicer refuses to use it.
static std::string escape(const std::string &s)
{
    std::string o;
    for (char c : s) {
        if (c == '\\') o += "\\\\";
        else if (c == '\n') o += "\\n";
        else o += c;
    }
    return o;
}

std::string engine_block(const std::string &layers_gcode, const LongPartsPlan *plan, double height, const BoundingBoxf &part,
                         const std::string &advance_gcode)
{
    std::ostringstream out;
    out << std::setprecision(10);
    out << ENGINE_BLOCK_START << "\n";
    out << "; revo_belt_mode = " << (plan != nullptr ? "long" : "plates") << "\n";
    out << "; revo_belt_height = " << height << "\n";
    if (plan != nullptr) {
        out << "; revo_belt_steps = " << int(plan->steps) << "\n; revo_belt_vsteps = " << int(plan->vsteps) << "\n"
            << "; revo_belt_tooth_width = " << plan->tooth_width << "\n; revo_belt_tooth_depth = " << plan->tooth_depth << "\n"
            << "; revo_belt_tooth_shift = " << plan->tooth_shift << "\n; revo_belt_tan_alpha = " << plan->tan_alpha << "\n"
            << "; revo_belt_step = " << plan->step << "\n; revo_belt_step_height = " << plan->step_height << "\n; revo_belt_seam = " << plan->seam << "\n"
            << "; revo_belt_advance = " << plan->advance << "\n; revo_belt_bed_y_min = " << plan->bed_y_min << "\n"
            << "; revo_belt_x_origin = " << plan->x_origin << "\n; revo_belt_x_shift = " << plan->x_shift << "\n; revo_belt_cloth = " << int(plan->cloth) << "\n"
            << "; revo_belt_overlap = " << plan->overlap << "\n; revo_belt_cell = " << plan->cell << "\n";
        out << "; revo_belt_part_defined = " << int(part.defined) << "\n";
        if (part.defined)
            out << "; revo_belt_part_y_min = " << part.min.y() << "\n; revo_belt_part_y_max = " << part.max.y() << "\n";
    }
    out << "; revo_belt_advance_gcode = " << escape(advance_gcode) << "\n";
    out << "; REVO_BELT_HEADER_END\n" << layers_gcode;
    if (!layers_gcode.empty() && layers_gcode.back() != '\n')
        out << "\n";
    out << "; REVO_BELT_END\n";
    return out.str();
}

} // namespace FlatBelt
} // namespace Slic3r
