#pragma once

#include <vector>

#include <wx/string.h>

class wxWindow;
class wxSizer;

namespace Slic3r {
class DynamicPrintConfig;
class Model;

namespace GUI {

// [r]evo PathFinder: the print profile that looks at the models on the plate and turns the [r]evo features on where
// they help (non-planar top, NonPlanar Current, supports, a brim for tall parts). Every decision comes with its reason.
struct PathFinderDecision
{
    wxString what; // e.g. "Non-planar top: on"
    wxString why;  // e.g. "the top slopes up to 8 degrees, the toolhead clears 12"
};

// Decides for the models on the plate and writes the settings into `print`. `full` is the full config of the
// selected presets (printer included).
std::vector<PathFinderDecision> pathfinder_decide(const Model &model, const DynamicPrintConfig &full, DynamicPrintConfig &print);

// The decisions of the last slice, shown on the PathFinder page of the print settings.
void      pathfinder_set_report(const std::vector<PathFinderDecision> &decisions);
// Creates the report text for the PathFinder page; it follows later reports while it exists.
wxSizer  *pathfinder_report_widget(wxWindow *parent);

}} // namespace Slic3r::GUI
