#pragma once
// PRESET KIT: a short view of the process settings for one example preset. The full Process tab holds over
// 300 settings; a kit lists only those that change the result for the shape the preset is made for, in groups,
// plus a short list of optional ones ("Others"). Everything else keeps the preset's value and stays one click
// away in the full view.
//
// A kit is a file of its own, resources/revo_kits/<preset name>.json, not a key of the preset, so the preset
// format stays as it is and profiles and projects load in any version. It is not in the vendor folder, whose
// unindexed files the profile tools remove. A preset without a kit file, and
// every user preset that does not inherit one, always shows the full view.
//
// A kit can give a value as a share of the nozzle diameter ("nozzle": {"layer_height": 70}). The slicer works it
// out for the selected printer's nozzle and writes it into the system preset in memory, so one preset fits every
// nozzle and switching the nozzle does not mark the preset modified.

#include <map>
#include <string>
#include <vector>

#include <wx/string.h>

namespace Slic3r {
class PresetBundle;
}

namespace Slic3r::GUI::Revo {

struct KitGroup
{
    std::string              id;   // vase, quality, speed, ... (kit_group_label)
    std::vector<std::string> keys; // print options, in the order shown
};

struct Kit
{
    std::string                   preset; // name of the system preset it belongs to
    std::vector<KitGroup>         groups;
    std::vector<std::string>      others;
    std::map<std::string, double> nozzle_percent; // option -> percent of the nozzle diameter
};

// The kit of the selected process preset, or of the system preset it inherits; nullptr when there is none.
const Kit* selected_kit(const PresetBundle& bundle);

// Writes the kit's nozzle-relative values for the selected printer into the selected system preset and its edited
// copy, leaving any value the user changed. Returns true when a value changed.
bool apply_nozzle_values(PresetBundle& bundle, const Kit& kit);

// The translated name of a kit group.
wxString kit_group_label(const std::string& id);

// Whether a preset with a kit opens in the kit view (the default) or in the full view.
bool kit_view_enabled();
void set_kit_view_enabled(bool enabled);

} // namespace Slic3r::GUI::Revo
