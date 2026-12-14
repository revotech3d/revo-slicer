#include "RevoKit.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "libslic3r/AppConfig.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Utils.hpp"

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <boost/nowide/fstream.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace Slic3r::GUI::Revo {

namespace {

// Kits of the bundled presets, read once.
const std::map<std::string, Kit>& kits()
{
    static const std::map<std::string, Kit> all = [] {
        std::map<std::string, Kit> out;
        const boost::filesystem::path dir = boost::filesystem::path(resources_dir()) / "revo_kits";
        boost::system::error_code     ec;
        if (!boost::filesystem::is_directory(dir, ec))
            return out;
        for (const auto& entry : boost::filesystem::directory_iterator(dir, ec)) {
            if (entry.path().extension() != ".json")
                continue;
            try {
                boost::nowide::ifstream in(entry.path().string());
                const nlohmann::json    j = nlohmann::json::parse(in);
                Kit                     kit;
                kit.preset = j.at("preset").get<std::string>();
                for (const auto& g : j.value("kit", nlohmann::json::array()))
                    kit.groups.push_back({g.at("group").get<std::string>(), g.at("keys").get<std::vector<std::string>>()});
                kit.others = j.value("others", std::vector<std::string>());
                // Keep the object alive for the loop: items() of a temporary dangles.
                const nlohmann::json nozzle = j.value("nozzle", nlohmann::json::object());
                for (const auto& [key, pct] : nozzle.items())
                    kit.nozzle_percent[key] = pct.get<double>();
                // A key the slicer does not know (a kit written for a newer version) is left out of the view.
                auto known = [](std::vector<std::string>& keys) {
                    keys.erase(std::remove_if(keys.begin(), keys.end(), [](const std::string& k) { return !print_config_def.has(k); }),
                               keys.end());
                };
                for (KitGroup& g : kit.groups)
                    known(g.keys);
                known(kit.others);
                out.emplace(kit.preset, std::move(kit));
            } catch (const std::exception& e) {
                BOOST_LOG_TRIVIAL(error) << "PRESET KIT: cannot read " << entry.path().string() << ": " << e.what();
            }
        }
        return out;
    }();
    return all;
}

} // namespace

const Kit* selected_kit(const PresetBundle& bundle)
{
    const PresetCollection& prints = bundle.prints;
    const Preset&           sel    = prints.get_selected_preset();
    auto                    it     = kits().find(sel.name);
    if (it == kits().end()) {
        // A user preset made from an example keeps its kit.
        const Preset* parent = prints.get_selected_preset_parent();
        if (parent != nullptr)
            it = kits().find(parent->name);
    }
    return it == kits().end() ? nullptr : &it->second;
}

bool apply_nozzle_values(PresetBundle& bundle, const Kit& kit)
{
    Preset& sel = bundle.prints.get_selected_preset();
    // Only the system preset follows the nozzle: in a user preset every value is the user's own.
    if (!sel.is_system || sel.name != kit.preset || kit.nozzle_percent.empty())
        return false;
    const DynamicPrintConfig& printer = bundle.printers.get_edited_preset().config;
    const auto*               nozzle  = printer.option<ConfigOptionFloats>("nozzle_diameter");
    if (nozzle == nullptr || nozzle->values.empty() || nozzle->values.front() <= 0.)
        return false;
    const double d     = nozzle->values.front();
    auto         limit = [&printer](const char* key, double fallback) {
        const auto* o = printer.option<ConfigOptionFloats>(key);
        return o != nullptr && !o->values.empty() && o->values.front() > 0. ? o->values.front() : fallback;
    };
    const double min_h = limit("min_layer_height", 0.04), max_h = limit("max_layer_height", 0.75 * d);

    DynamicPrintConfig& edited  = bundle.prints.get_edited_preset().config;
    bool                changed = false;
    for (const auto& [key, pct] : kit.nozzle_percent) {
        auto* sys = sel.config.option<ConfigOptionFloat>(key);
        auto* ed  = edited.option<ConfigOptionFloat>(key);
        if (sys == nullptr || ed == nullptr)
            continue; // only plain heights and lengths in mm
        double v = std::round(d * pct / 100. / 0.02) * 0.02;
        if (key == "layer_height" || key == "initial_layer_print_height")
            v = std::clamp(v, min_h, max_h);
        if (std::abs(sys->value - v) < 1e-6)
            continue;
        // A value the user typed over the preset's stays.
        if (std::abs(ed->value - sys->value) < 1e-6)
            ed->value = v;
        sys->value = v;
        changed    = true;
    }
    return changed;
}

wxString kit_group_label(const std::string& id)
{
    // TRN Group of settings in the PRESET KIT view of the process settings.
    if (id == "vase") return _L("Spiral vase");
    if (id == "quality") return _L("Quality");
    if (id == "strength") return _L("Strength");
    if (id == "speed") return _L("Speed");
    if (id == "support") return _L("Support");
    if (id == "first_layer") return _L("First layer");
    if (id == "surface") return _L("Top surface");
    if (id == "temperature") return _L("Temperature");
    if (id == "nonplanar") return _L("Non-planar layers");
    if (id == "zones") return _L("Zone brush");
    if (id == "belt") return _L("Belt");
    return from_u8(id);
}

bool kit_view_enabled()
{
    const AppConfig* cfg = wxGetApp().app_config;
    return cfg == nullptr || !cfg->has("revo_kit_view") || cfg->get_bool("revo_kit_view");
}

void set_kit_view_enabled(bool enabled)
{
    if (AppConfig* cfg = wxGetApp().app_config)
        cfg->set("revo_kit_view", enabled ? "1" : "0");
}

} // namespace Slic3r::GUI::Revo
