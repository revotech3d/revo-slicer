#include "RevoPathFinder.hpp"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/weakref.h>

#include "I18N.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/NonPlanar.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/TriangleMeshSlicer.hpp"

namespace Slic3r { namespace GUI {

namespace {

// What PathFinder reads from one model on the plate.
struct Shape
{
    double height       { 0. };
    double top_tilt_max { 0. };  // steepest slope of the upward faces near the top, degrees
    double curved_share { 0. };  // share of the upward area near the top that is tilted 1 degree or more
    double up_area      { 0. };
    std::vector<std::pair<double, double>> top_tilts; // (tilt in degrees, area) of the upward faces near the top
    size_t top_holes    { 0 };   // holes through the top
    double overhang_mm2 { 0. };  // area of faces pointing down more than 45 degrees, off the bed
    double base_min_mm  { 0. };  // smaller side of the first-layer footprint
};

Shape analyse(const ModelObject &object)
{
    Shape        s;
    TriangleMesh mesh = object.mesh();
    if (! object.instances.empty())
        mesh.transform(object.instances.front()->get_matrix());
    const indexed_triangle_set &its = mesh.its;
    if (its.indices.empty())
        return s;
    BoundingBoxf3 bb = mesh.bounding_box();
    s.height         = bb.max.z() - bb.min.z();
    const double z0 = bb.min.z(), top = bb.max.z();
    double up_area = 0., curved_area = 0.;
    for (const stl_triangle_vertex_indices &f : its.indices) {
        const Vec3d a = its.vertices[f[0]].cast<double>(), b = its.vertices[f[1]].cast<double>(), c = its.vertices[f[2]].cast<double>();
        Vec3d        n    = (b - a).cross(c - a);
        const double area = 0.5 * n.norm();
        if (area <= 0.)
            continue;
        n.normalize();
        const double cz = (a.z() + b.z() + c.z()) / 3.;
        if (n.z() > std::cos(M_PI / 6.) && cz > top - std::max(3., 0.3 * s.height)) {
            const double tilt = std::acos(std::clamp(n.z(), -1., 1.)) * 180. / M_PI;
            up_area += area;
            s.top_tilts.emplace_back(tilt, area);
            if (tilt >= 1.) {
                curved_area += area;
                s.top_tilt_max = std::max(s.top_tilt_max, tilt);
            }
        }
        if (n.z() < -std::sin(M_PI / 4.) && cz > z0 + 0.5)
            s.overhang_mm2 += area;
    }
    s.curved_share = up_area > 0. ? curved_area / up_area : 0.;
    s.up_area      = up_area;
    const std::vector<float>       zs     = {float(top - std::min(1.0, 0.1 * s.height)), float(z0 + 0.2)};
    const std::vector<ExPolygons>  slices = slice_mesh_ex(its, zs);
    if (slices.size() == 2) {
        for (const ExPolygon &ex : slices[0])
            s.top_holes += ex.holes.size();
        const BoundingBox base = get_extents(slices[1]);
        if (base.defined)
            s.base_min_mm = unscaled(std::min(base.size().x(), base.size().y()));
    }
    return s;
}

} // namespace

std::vector<PathFinderDecision> pathfinder_decide(const Model &model, const DynamicPrintConfig &full, DynamicPrintConfig &print)
{
    std::vector<PathFinderDecision> out;
    auto set_bool = [&print](const char *key, bool v) { print.set_key_value(key, new ConfigOptionBool(v)); };
    auto yes_no   = [](bool v) { return v ? _L("on") : _L("off"); };

    std::vector<Shape> shapes;
    for (const ModelObject *object : model.objects)
        shapes.push_back(analyse(*object));
    if (shapes.empty())
        return out;

    // The steepest slope the toolhead clears, from the printer's toolhead outline.
    PrintConfig pc;
    pc.apply(full, true);
    double tallest = 0.;
    for (const Shape &s : shapes)
        tallest = std::max(tallest, s.height);
    const double limit = nozzle_clearance_angle_deg(toolhead_profile(pc), pc.flat_belt_head_clearance_z.value,
                                                    pc.flat_belt_head_clearance_y.value, tallest);

    // Non-planar top: one model whose top is curved and within the toolhead limit.
    const Shape &first = shapes.front();
    bool         nonplanar = false;
    wxString     why;
    if (shapes.size() > 1)
        why = _L("more than one model on the plate; curved layers need a single model");
    else if (first.curved_share < 0.2)
        why = _L("the top is flat, flat layers print it best");
    else {
        // The curved layers follow the top up to the toolhead limit and keep their steps where it is steeper,
        // so what counts is how much of the top lies within the limit.
        double within = 0.;
        for (const auto &[tilt, area] : first.top_tilts)
            if (tilt >= 1. && tilt <= limit + 0.5)
                within += area;
        const double share = first.up_area > 0. ? within / first.up_area : 0.;
        if (share < 0.2)
            why = wxString::Format(_L("only %.0f%% of the top is within the %.0f° the toolhead clears; flat layers print it best"),
                                   100. * share, limit);
        else {
            nonplanar = true;
            why = first.top_tilt_max > limit + 0.5 ?
                wxString::Format(_L("%.0f%% of the top is curved within the %.0f° the toolhead clears; the parts steeper than that, up to %.0f°, keep their steps"),
                                 100. * share, limit, first.top_tilt_max) :
                wxString::Format(_L("%.0f%% of the top is curved, up to %.0f°, within the %.0f° the toolhead clears"),
                                 100. * first.curved_share, first.top_tilt_max, limit);
        }
    }
    set_bool("nonplanar_layers", nonplanar);
    set_bool("nonplanar_top_along_slope", nonplanar);
    out.push_back({_L("Non-planar top") + ": " + yes_no(nonplanar), why});

    // NonPlanar Current: the curved top has holes.
    const bool current = nonplanar && first.top_holes > 0;
    set_bool("nonplanar_top_around_holes", current);
    if (nonplanar)
        out.push_back({_L("NonPlanar Current") + ": " + yes_no(current),
                       current ? wxString::Format(_L("%zu holes in the top: the lines flow around them"), first.top_holes) :
                                 _L("no holes in the top, straight lines along the slope")});

    // Supports only where something hangs out.
    double overhang = 0.;
    for (const Shape &s : shapes)
        overhang = std::max(overhang, s.overhang_mm2);
    const bool support = overhang >= 25.;
    set_bool("enable_support", support);
    if (support) {
        print.set_key_value("support_type", new ConfigOptionEnum<SupportType>(stTreeAuto));
        print.set_key_value("support_style", new ConfigOptionEnum<SupportMaterialStyle>(smsTreeOrganic));
    }
    out.push_back({_L("Supports") + ": " + (support ? _L("organic") : _L("off")),
                   support ? wxString::Format(_L("%.0f mm² hang out more than 45°"), overhang) :
                             _L("nothing hangs out more than 45°, the part prints without supports")});

    // A brim that tears off for tall, narrow parts.
    double ratio = 0.;
    for (const Shape &s : shapes)
        if (s.base_min_mm > 0.)
            ratio = std::max(ratio, s.height / s.base_min_mm);
    const bool brim = ratio >= 3.;
    set_bool("perforated_brim", brim);
    if (brim) {
        print.set_key_value("brim_type", new ConfigOptionEnum<BrimType>(btOuterOnly));
        print.set_key_value("brim_width", new ConfigOptionFloat(5.));
    }
    out.push_back({_L("Perforated brim") + ": " + yes_no(brim),
                   brim ? wxString::Format(_L("the part is %.1f times taller than its base is wide; the brim keeps it standing and tears off"), ratio) :
                          _L("the base is wide enough to stand on its own")});

    // Always: the strength and motion features of the profile.
    out.push_back({_L("Strength and motion: on"),
                   _L("interlocking walls, infill along the loads, continuous paths and RevoEngine motion are always on in PathFinder")});
    return out;
}

namespace {
wxString                  g_report;
wxWeakRef<wxStaticText>   g_report_text;
}

void pathfinder_set_report(const std::vector<PathFinderDecision> &decisions)
{
    g_report.clear();
    for (const PathFinderDecision &d : decisions)
        g_report += "• " + d.what + "\n   " + d.why + "\n";
    if (g_report_text) {
        g_report_text->SetLabel(g_report);
        g_report_text->Wrap(g_report_text->GetParent()->FromDIP(300));
        g_report_text->GetParent()->Layout();
    }
}

wxSizer *pathfinder_report_widget(wxWindow *parent)
{
    auto *text = new wxStaticText(parent, wxID_ANY,
        g_report.empty() ? _L("Slice the plate to see what PathFinder decided and why.") : g_report);
    text->Wrap(parent->FromDIP(300));
    g_report_text = text;
    auto *sizer = new wxBoxSizer(wxHORIZONTAL);
    sizer->Add(text, 1, wxEXPAND);
    return sizer;
}

}} // namespace Slic3r::GUI
