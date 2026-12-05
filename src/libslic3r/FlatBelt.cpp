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
#include <sstream>
#include <vector>

namespace Slic3r {
namespace FlatBelt {

// Kept clear at the front and back edge of the bed.
static constexpr double BED_MARGIN = 5.;
// The toolhead clearance is used at 80 %, so a slightly bigger toolhead than measured still clears.
// CLEARANCE_SAFETY is declared in FlatBelt.hpp.
static constexpr double TRAVEL_HOP = 0.4;

LongPartsPlan plan_long_parts(const PrintConfig &config, double part_height, size_t layer_count)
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
    const double steps_seam = double(layer_count) * plan.step;

    switch (config.flat_belt_seam.value) {
    case FlatBeltSeam::Steps: plan.steps = true; break;
    case FlatBeltSeam::VSteps:
        plan.steps       = plan.vsteps = true;
        plan.tooth_width = config.flat_belt_tooth_width.value;
        plan.tooth_depth = config.flat_belt_tooth_depth.value;
        plan.tooth_shift = config.flat_belt_tooth_shift.value;
        break;
    case FlatBeltSeam::Slope: plan.steps = false; break;
    // Steps are the stronger joint; take them when they leave at least half the bed to print on.
    default: plan.steps = steps_seam <= 0.5 * window; break;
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

struct Move
{
    double x0, y0, x1, y1; // XY before and after
    double e;              // relative E
    double f;              // feed rate in effect, mm/min
    bool   xy;             // moves in XY
};

struct Item
{
    bool        is_move = false;
    Move        move{};
    std::string raw;
};

struct Layer
{
    double            z = 0.;
    std::vector<Item> items;
    double            y_min = std::numeric_limits<double>::max(); // of the extrusions
    double            y_max = std::numeric_limits<double>::lowest();
};

bool read_param(const std::string &line, char key, double &out)
{
    for (size_t i = 0; i < line.size(); ++i) {
        if (line[i] == ';') break;
        if (line[i] == key && (i == 0 || line[i - 1] == ' ')) {
            out = std::atof(line.c_str() + i + 1);
            return true;
        }
    }
    return false;
}

// Part of the segment a-b with y in [lo, hi], as parameters t0 < t1 along it.
bool clip_y(double ya, double yb, double lo, double hi, double &t0, double &t1)
{
    t0 = 0.; t1 = 1.;
    const double dy = yb - ya;
    if (std::abs(dy) < 1e-9)
        return ya >= lo && ya <= hi;
    double ta = (lo - ya) / dy, tb = (hi - ya) / dy;
    if (ta > tb) std::swap(ta, tb);
    t0 = std::max(0., ta);
    t1 = std::min(1., tb);
    return t1 - t0 > 1e-9;
}

// V-steps: how far the boundary reaches back (towards -Y) at x on a layer, 0 at the tooth tips and the
// tooth depth in the valleys; a triangle wave along X, shifted by tooth_shift of a tooth per layer.
double tooth_offset(const LongPartsPlan &plan, double x, size_t layer_idx)
{
    double phase = (x - plan.x_origin) / plan.tooth_width + double(layer_idx) * plan.tooth_shift;
    phase -= std::floor(phase);
    return plan.tooth_depth * (1. - std::abs(2. * phase - 1.));
}

// Parts of the move a-b inside the band lo - offset(x) <= y <= hi - offset(x), as parameter
// intervals along it. The offset is linear between the tooth tips and valleys, so the move is cut
// there and each piece clipped against two straight lines.
std::vector<std::pair<double, double>> clip_teeth(const LongPartsPlan &plan, size_t layer_idx, double xa, double ya,
                                                  double xb, double yb, bool has_lo, double lo, bool has_hi, double hi)
{
    std::vector<double> cuts{0., 1.};
    const double dx = xb - xa;
    if (std::abs(dx) > 1e-9) {
        // phase(x) = x / W + s crosses a multiple of 1/2 at x = (n / 2 - s) * W
        const double s  = double(layer_idx) * plan.tooth_shift;
        const double x0 = plan.x_origin;
        const double p0 = 2. * ((std::min(xa, xb) - x0) / plan.tooth_width + s), p1 = 2. * ((std::max(xa, xb) - x0) / plan.tooth_width + s);
        for (double n = std::ceil(p0); n <= p1; n += 1.) {
            const double t = (x0 + (n / 2. - s) * plan.tooth_width - xa) / dx;
            if (t > 0. && t < 1.) cuts.push_back(t);
        }
        std::sort(cuts.begin(), cuts.end());
    }
    std::vector<std::pair<double, double>> out;
    for (size_t i = 0; i + 1 < cuts.size(); ++i) {
        const double a = cuts[i], b = cuts[i + 1];
        if (b - a < 1e-12) continue;
        // g(t) = y(t) + offset(x(t)) is linear on [a, b]; keep lo <= g <= hi
        auto g = [&](double t) { return ya + t * (yb - ya) + tooth_offset(plan, xa + t * dx, layer_idx); };
        const double ga = g(a), gb = g(b);
        double t0 = a, t1 = b;
        auto limit = [&](double bound, bool keep_above) {
            if (std::abs(gb - ga) < 1e-12) {
                if (keep_above ? ga < bound : ga > bound) t1 = t0 - 1.; // nothing on this piece
                return;
            }
            const double t = a + (bound - ga) / (gb - ga) * (b - a);
            if ((gb > ga) == keep_above) t0 = std::max(t0, t); // g rises: the kept part starts at t
            else                         t1 = std::min(t1, t);
        };
        if (has_lo) limit(lo, true);
        if (has_hi) limit(hi, false);
        if (t1 - t0 > 1e-9) {
            if (!out.empty() && std::abs(out.back().second - t0) < 1e-9) out.back().second = t1;
            else out.emplace_back(t0, t1);
        }
    }
    return out;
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
    const double recede = plan.steps ? double(layer_idx) * plan.step : z / plan.tan_alpha;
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

namespace {

class Emitter
{
public:
    Emitter(std::ostringstream &out, double retract, double retract_f, double travel_f)
        : m_out(out), m_retract(retract), m_retract_f(retract_f), m_travel_f(travel_f) {}

    void set_shift(double dy) { m_dy = dy; }
    void set_layer_z(double z) { m_z = z; }
    void approach_from_above(double z) { m_high = true; m_cur_z = z; m_has_pos = false; }
    // The extruder is already retracted (a repeated block that starts where the previous one ended).
    void assume_retracted() { m_retracted = true; }
    // Travels on the same layer up to this long go straight, without a retract or a hop (Endless cloth: the
    // lines of the mesh are cut into short pieces, and a retract with a hop between each two stalled the print).
    void set_free_travel(double d) { m_free_travel = d; }

    void extrude(double xa, double ya, double xb, double yb, double e, double f)
    {
        if (!m_has_pos || std::hypot(xa - m_x, ya - m_y) > 1e-3 || std::abs(m_cur_z - m_z) > 1e-6)
            travel(xa, ya);
        if (m_retracted) {
            m_out << "G1 E" << fmt(m_retract) << " F" << fmt(m_retract_f) << "\n";
            m_retracted = false;
        }
        m_out << "G1 X" << fmt(xb) << " Y" << fmt(yb + m_dy) << " E" << fmt5(e) << " F" << fmt(f) << "\n";
        m_x = xb; m_y = yb;
    }

    void retract()
    {
        if (!m_retracted) {
            m_out << "G1 E-" << fmt(m_retract) << " F" << fmt(m_retract_f) << "\n";
            m_retracted = true;
        }
    }

    void lift_to(double z)
    {
        retract();
        m_out << "G1 Z" << fmt(z) << " F600\n";
        m_cur_z = z;
    }

private:
    void travel(double x, double y)
    {
        if (!m_high && m_has_pos && std::abs(m_cur_z - m_z) < 1e-6 && std::hypot(x - m_x, y - m_y) <= m_free_travel) {
            m_out << "G0 X" << fmt(x) << " Y" << fmt(y + m_dy) << " F" << fmt(m_travel_f) << "\n";
            m_x = x; m_y = y;
            return;
        }
        retract();
        if (m_high) {
            // After a belt advance: over the new start point first, only then down.
            m_out << "G0 X" << fmt(x) << " Y" << fmt(y + m_dy) << " F" << fmt(m_travel_f) << "\n";
            m_out << "G1 Z" << fmt(m_z) << " F600\n";
            m_high = false;
        } else {
            m_out << "G1 Z" << fmt(m_z + TRAVEL_HOP) << " F600\n";
            m_out << "G0 X" << fmt(x) << " Y" << fmt(y + m_dy) << " F" << fmt(m_travel_f) << "\n";
            m_out << "G1 Z" << fmt(m_z) << " F600\n";
        }
        m_cur_z = m_z;
        m_x = x; m_y = y; m_has_pos = true;
    }

    static std::string fmt(double v) { char b[32]; std::snprintf(b, sizeof(b), "%.3f", v); return b; }
    static std::string fmt5(double v) { char b[32]; std::snprintf(b, sizeof(b), "%.5f", v); return b; }

    std::ostringstream &m_out;
    double m_retract, m_retract_f, m_travel_f;
    double m_dy = 0., m_z = 0., m_cur_z = 0., m_x = 0., m_y = 0., m_free_travel = 0.;
    bool   m_has_pos = false, m_retracted = false, m_high = false;
};

} // namespace

// Parses the layers' G-code into layers of extrusion moves (with their start and end points) and raw
// lines; the travels, retracts, wipes and Z hops are left out, the emitter makes its own. Returns the
// extent of the extrusions along Y; false when there are none.
static bool parse_layers(const std::string &layers_gcode, std::vector<Layer> &layers, double &y_front, double &y_back)
{
    layers.assign(1, Layer{}); // layers[0]: whatever comes before the first layer change
    double x = 0., y = 0., f = 1800.;
    {
        std::istringstream in(layers_gcode);
        std::string line;
        while (std::getline(in, line)) {
            if (line.rfind(";LAYER_CHANGE", 0) == 0)
                layers.emplace_back();
            Layer &layer = layers.back();
            const bool g0 = line.rfind("G0 ", 0) == 0, g1 = line.rfind("G1 ", 0) == 0;
            if (line.rfind("G2 ", 0) == 0 || line.rfind("G3 ", 0) == 0)
                throw SlicingError(_u8L("Long parts Belt mode needs Arc fitting disabled."));
            if (line.rfind(";Z:", 0) == 0 && layers.size() > 1)
                layer.z = std::atof(line.c_str() + 3);
            if (!g0 && !g1) {
                Item it; it.raw = line;
                layer.items.push_back(std::move(it));
                continue;
            }
            Move m{x, y, x, y, 0., f, false};
            double v;
            if (read_param(line, 'F', v)) f = m.f = v;
            if (read_param(line, 'X', v)) m.x1 = v;
            if (read_param(line, 'Y', v)) m.y1 = v;
            if (read_param(line, 'E', v)) m.e = v;
            if (read_param(line, 'Z', v) && layer.z == 0. && layers.size() > 1) layer.z = v;
            m.xy = std::hypot(m.x1 - m.x0, m.y1 - m.y0) > 1e-9;
            x = m.x1; y = m.y1;
            if (m.xy && m.e > 0.) {
                layer.y_min = std::min({layer.y_min, m.y0, m.y1});
                layer.y_max = std::max({layer.y_max, m.y0, m.y1});
                Item it; it.is_move = true; it.move = m;
                layer.items.push_back(std::move(it));
            }
            // Travels, retracts, wipes and Z hops are left out: the emitter makes its own.
        }
    }
    // A layer's height: the Z the layer change moved to (the first Z found in it).
    y_front = std::numeric_limits<double>::max();
    y_back  = std::numeric_limits<double>::lowest();
    for (size_t i = 1; i < layers.size(); ++i) {
        y_front = std::min(y_front, layers[i].y_min);
        y_back  = std::max(y_back, layers[i].y_max);
        if (layers[i].z == 0.)
            layers[i].z = layers[i - 1].z;
    }
    return layers.size() >= 2 && y_front <= y_back;
}

std::string segment_long_parts(const std::string   &layers_gcode,
                               const LongPartsPlan &plan,
                               const PrintConfig   &config,
                               double               part_height,
                               const BoundingBoxf  &part,
                               const std::string   &advance_gcode)
{
    // 1) Parse into layers, with every move's start and end point.
    std::vector<Layer> layers;
    double y_front, y_back;
    if (!parse_layers(layers_gcode, layers, y_front, y_back))
        return layers_gcode;

    // 2) Segment boundaries along the part: Ys_j = j * advance + seam, receding with each layer. They are
    //    measured from the part's outline, the same as the cuts in its layers (cut_long_parts_layers), so
    //    every path lies inside one segment.
    if (part.defined) {
        y_front = part.min.y();
        y_back  = part.max.y();
    }
    const double length = y_back - y_front;
    const size_t n_seg  = long_parts_segments(plan, length);
    auto boundary = [&](size_t j, size_t layer_idx /* 0 based */) {
        return long_parts_boundary(plan, y_front, j, layer_idx, layers[layer_idx + 1].z);
    };

    const double retract   = config.retraction_length.get_at(0);
    const double retract_f = 60. * config.retraction_speed.get_at(0);
    const double travel_v  = config.travel_speed.get_at(0);
    const double travel_f  = 60. * (std::isfinite(travel_v) && travel_v > 0. ? travel_v : 150.);

    const bool endless = config.flat_belt_endless.value || plan.cloth;
    if (endless && n_seg < 3)
        throw SlicingError(format(_u8L("Endless printing repeats a middle segment of the part, so the model must be at least %1% mm long."),
                                  std::lround(2. * plan.advance + plan.seam + 1.)));

    std::ostringstream out;
    Emitter em(out, retract, retract_f, travel_f);
    // Endless cloth: hops between the pieces of the mesh lines stay over the cloth, up to two infill cells
    if (plan.cloth)
        em.set_free_travel(2. * std::max(plan.cell, 5.));
    for (const Item &it : layers.front().items)
        if (!it.is_move)
            out << it.raw << "\n";
    // Revo OS (FLAT_BELT_INFO in revo.cfg): the screen counts segments instead of a file percentage, and
    // shows the belt length printed for Endless (START: the part's length on the belt after the first segment).
    {
        const int target = endless ? (config.flat_belt_endless_count.value > 0 ? 1 + config.flat_belt_endless_count.value : 0) : int(n_seg);
        char info[256];
        std::snprintf(info, sizeof(info),
                      "FLAT_BELT_INFO MODE=%s TARGET=%d LOOP=%d FILE_UNITS=%d ADVANCE=%.3f START=%.1f UNIT=segment ENDLESS=%d SEGMENTS=%d%s\n",
                      endless ? "endless" : "long", target, endless ? 1 : 0, endless ? 2 : int(n_seg), plan.advance,
                      plan.advance + plan.seam, endless ? 1 : 0, endless ? 0 : int(n_seg),
                      // Endless cloth counts like Endless; CLOTH=1 only names it on the printer
                      plan.cloth ? " CLOTH=1" : "");
        out << info;
    }

    // paths the replay had to cut at a boundary; the layers are cut along the seam while slicing, so none should
    size_t clipped = 0;
    auto emit_segment = [&](size_t k) {
        // Segment k sits on the bed after k advances, in the print zone at the back of the bed.
        em.set_shift(plan.bed_y_min - y_front - double(k) * plan.advance);
        for (size_t li = 1; li < layers.size(); ++li) {
            const Layer &layer = layers[li];
            const bool   has_lo = k > 0, has_hi = k + 1 < n_seg;
            // Endless cloth: the layers are not cut, so this segment's lines run on into the previous one to weld the seam
            const double lo = has_lo ? boundary(k, li - 1) - (plan.cloth ? plan.overlap : 0.) : std::numeric_limits<double>::lowest();
            const double hi = has_hi ? boundary(k + 1, li - 1) : std::numeric_limits<double>::max();
            // V-steps: the boundary reaches back by up to one tooth depth from these
            const double reach = plan.vsteps ? plan.tooth_depth : 0.;
            if (layer.y_max < lo - reach || layer.y_min > hi)
                continue;
            em.set_layer_z(layer.z);
            for (const Item &it : layer.items) {
                if (!it.is_move) {
                    out << it.raw << "\n";
                    continue;
                }
                const Move &m = it.move;
                if (plan.vsteps) {
                    for (const auto &[t0, t1] : clip_teeth(plan, li - 1, m.x0, m.y0, m.x1, m.y1, has_lo, lo, has_hi, hi)) {
                        if (t1 - t0 < 1. - 1e-6) ++clipped;
                        em.extrude(m.x0 + t0 * (m.x1 - m.x0), m.y0 + t0 * (m.y1 - m.y0),
                                   m.x0 + t1 * (m.x1 - m.x0), m.y0 + t1 * (m.y1 - m.y0), m.e * (t1 - t0), m.f);
                    }
                    continue;
                }
                double t0, t1;
                if (!clip_y(m.y0, m.y1, lo, hi, t0, t1))
                    continue;
                if (t1 - t0 < 1. - 1e-6) ++clipped;
                em.extrude(m.x0 + t0 * (m.x1 - m.x0), m.y0 + t0 * (m.y1 - m.y0),
                           m.x0 + t1 * (m.x1 - m.x0), m.y0 + t1 * (m.y1 - m.y0), m.e * (t1 - t0), m.f);
            }
        }
    };
    auto emit_advance = [&]() {
        const double safe_z = part_height + config.flat_belt_lift.value;
        out << "; FLAT_BELT_ADVANCE\n";
        em.lift_to(safe_z);
        out << advance_gcode << (advance_gcode.empty() || advance_gcode.back() == '\n' ? "" : "\n");
        em.approach_from_above(safe_z);
    };

    if (endless) {
        // The first segment has the part's front end. Every later one is the same middle
        // segment at the same place on the bed (the belt has carried the rest forward), so it is
        // written once and repeated by Klipper's [sdcard_loop] until the print is stopped, or
        // flat_belt_endless_count times. SDCARD_LOOP_DESIST ends it after the current segment.
        // The loop runs until stopped: FLAT_BELT_UNIT_DONE ends it at the target, which the printer can change.
        out << "; FLAT_BELT_SEGMENT 1\n";
        emit_segment(0);
        em.retract(); // the loop body starts and ends retracted, so every pass sees the same state
        out << "FLAT_BELT_UNIT_DONE\n";
        out << "SDCARD_LOOP_BEGIN COUNT=0\n";
        emit_advance();
        out << "; FLAT_BELT_SEGMENT REPEAT\n";
        emit_segment(1);
        em.retract();
        out << "FLAT_BELT_UNIT_DONE\n";
        out << "SDCARD_LOOP_END\n";
    } else {
        for (size_t k = 0; k < n_seg; ++k) {
            out << "; FLAT_BELT_SEGMENT " << (k + 1) << "/" << n_seg << "\n";
            emit_segment(k);
            out << "FLAT_BELT_UNIT_DONE\n";
            if (k + 1 < n_seg)
                emit_advance();
        }
    }
    em.retract();
    out << "; FLAT_BELT_CLIPPED_PATHS " << clipped << "\n";
    return out.str();
}

std::string repeat_plates(const std::string                         &layers_gcode,
                          const PrintConfig                         &config,
                          double                                     plate_height,
                          const std::function<std::string(double)>  &advance_gcode)
{
    std::vector<Layer> layers;
    double y_front, y_back;
    if (!parse_layers(layers_gcode, layers, y_front, y_back))
        return layers_gcode;
    // The printed plate moves forward by its depth plus the gap, so the next one prints on a clear bed.
    const double advance = y_back - y_front + config.flat_belt_object_gap.value;
    const int    copies  = std::max(0, config.flat_belt_copies.value);

    const double retract   = config.retraction_length.get_at(0);
    const double retract_f = 60. * config.retraction_speed.get_at(0);
    const double travel_v  = config.travel_speed.get_at(0);
    const double travel_f  = 60. * (std::isfinite(travel_v) && travel_v > 0. ? travel_v : 150.);
    const double safe_z    = plate_height + config.flat_belt_lift.value;

    std::ostringstream out;
    for (const Item &it : layers.front().items)
        if (!it.is_move)
            out << it.raw << "\n";
    // Revo OS (FLAT_BELT_INFO in revo.cfg): the screen counts plates, and the printer can change how many.
    {
        char info[256];
        std::snprintf(info, sizeof(info),
                      "FLAT_BELT_INFO MODE=plates TARGET=%d LOOP=1 FILE_UNITS=1 ADVANCE=%.3f UNIT=plate ENDLESS=%d SEGMENTS=%d\n",
                      copies, advance, copies == 0 ? 1 : 0, copies);
        out << info;
    }
    // Every plate is the same text: it starts and ends retracted, lifted to safe_z.
    {
        Emitter em(out, retract, retract_f, travel_f);
        em.retract();
    }
    std::ostringstream plate_out;
    {
        Emitter em(plate_out, retract, retract_f, travel_f);
        em.assume_retracted();
        em.lift_to(safe_z);
        em.approach_from_above(safe_z);
        for (size_t li = 1; li < layers.size(); ++li) {
            em.set_layer_z(layers[li].z);
            for (const Item &it : layers[li].items) {
                if (!it.is_move)
                    plate_out << it.raw << "\n";
                else
                    em.extrude(it.move.x0, it.move.y0, it.move.x1, it.move.y1, it.move.e, it.move.f);
            }
        }
        em.lift_to(safe_z);
    }
    std::string advance_block = "; FLAT_BELT_ADVANCE\n" + advance_gcode(advance);
    if (!advance_block.empty() && advance_block.back() != '\n')
        advance_block += '\n';

    // One plate repeated by Klipper's [sdcard_loop] until stopped; FLAT_BELT_UNIT_DONE ends the loop when
    // the printer's target (flat_belt_copies, 0 = until stopped, changeable while printing) is reached. The
    // belt carries every plate forward when it is done, the last one included.
    out << "SDCARD_LOOP_BEGIN COUNT=0\n; FLAT_BELT_PLATE REPEAT\n" << plate_out.str() << "FLAT_BELT_UNIT_DONE\n"
        << advance_block << "SDCARD_LOOP_END\n";
    return out.str();
}

} // namespace FlatBelt
} // namespace Slic3r
