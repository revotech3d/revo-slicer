#include "RevoBook.hpp"

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "OptionsGroup.hpp"
#include "Plater.hpp"
#include "Tab.hpp"
#include "Widgets/WebView.hpp"
#include "libslic3r/Config.hpp"
#include "libslic3r/Format/ProjectStrategy.hpp"
#include "libslic3r/Preset.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/Utils.hpp"

#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <nlohmann/json.hpp>

#include <string>
#include <utility>

#include <wx/colour.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/string.h>
#include <wx/utils.h>
#include <wx/webview.h>

namespace Slic3r::GUI::Revo {

namespace {

const char* mode_name(ConfigOptionMode mode)
{
    switch (mode) {
    case comSimple: return "simple";
    case comAdvanced: return "advanced";
    default: return "develop";
    }
}

const char* type_name(Preset::Type type)
{
    switch (type) {
    case Preset::TYPE_PRINT: return "print";
    case Preset::TYPE_FILAMENT: return "filament";
    default: return "printer";
    }
}

std::string tr(const std::string& msgid) { return msgid.empty() ? msgid : I18N::translate_utf8(msgid); }

// The pages, groups and options of one settings tab, in the order the tab shows them. Labels and tooltips are
// translated here, so the manual follows the UI language without a translation of its own.
nlohmann::json tab_json(Preset::Type type)
{
    Tab* tab = wxGetApp().get_tab(type);
    if (!tab)
        return nullptr; // not built yet: the page asks again
    nlohmann::json pages = nlohmann::json::array();
    for (const PageShp& page : tab->pages()) {
        if (!page)
            continue;
        nlohmann::json groups = nlohmann::json::array();
        for (const ConfigOptionsGroupShp& group : page->m_optgroups) {
            nlohmann::json options = nlohmann::json::array();
            for (const Line& line : group->get_lines()) {
                if (line.is_separator())
                    continue;
                const bool single = line.get_options().size() == 1;
                for (const Option& opt : line.get_options()) {
                    const ConfigOptionDef& def   = opt.opt;
                    const std::string      key   = opt.opt_id.substr(0, opt.opt_id.find('#'));
                    std::string            label = single && !line.label.empty() ? into_u8(line.label) : tr(def.label);
                    if (label.empty())
                        label = tr(def.full_label);
                    if (label.empty())
                        label = key;
                    options.push_back({{"key", key},
                                       {"label", label},
                                       {"label_en", single && !line.label_en.empty() ? into_u8(line.label_en) : def.label},
                                       {"tooltip", tr(def.tooltip)},
                                       {"sidetext", tr(def.sidetext)},
                                       {"mode", mode_name(def.mode)}});
                }
            }
            if (!options.empty())
                groups.push_back({{"title", tr(into_u8(group->title))}, {"title_en", into_u8(group->title)}, {"options", std::move(options)}});
        }
        if (!groups.empty())
            pages.push_back({{"title", into_u8(Tab::translate_category(page->title(), type))},
                             {"title_en", into_u8(page->title())},
                             {"groups", std::move(groups)}});
    }
    return {{"type", type_name(type)}, {"title", into_u8(tab->title())}, {"pages", std::move(pages)}};
}

class BookPanel : public wxPanel
{
public:
    BookPanel(wxWindow* parent, std::string view) : wxPanel(parent, wxID_ANY), m_view(std::move(view))
    {
        SetBackgroundColour(wxColour("#05080c"));
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        m_browser   = WebView::CreateWebView(this, wxEmptyString);
        if (m_browser) {
            sizer->Add(m_browser, 1, wxEXPAND);
            m_browser->Bind(wxEVT_WEBVIEW_SCRIPT_MESSAGE_RECEIVED, &BookPanel::on_message, this);
            CallAfter([this] {
                wxString       url  = file_url_from_path(boost::filesystem::path(resources_dir()) / "web" / "book" / "index.html");
                const wxString lang = wxGetApp().current_language_code_safe();
                url += "?view=" + from_u8(m_view);
                if (!lang.empty())
                    url += "&lang=" + lang;
                WebView::LoadUrl(m_browser, url);
            });
        }
        SetSizer(sizer);
    }

private:
    void call(const char* fn, const nlohmann::json& arg) { WebView::RunScript(m_browser, wxString::Format("%s(%s)", fn, from_u8(arg.dump()))); }

    void on_message(wxWebViewEvent& evt)
    {
        nlohmann::json msg;
        try {
            msg = nlohmann::json::parse(into_u8(evt.GetString()));
        } catch (...) {
            return;
        }
        // No window work on the stack of a script message.
        CallAfter([this, msg] { handle(msg); });
    }

    void handle(const nlohmann::json& msg)
    {
        const std::string cmd = msg.value("cmd", "");
        if (cmd == "manual")
            call("Book.onManual", nlohmann::json::array({tab_json(Preset::TYPE_PRINT), tab_json(Preset::TYPE_FILAMENT),
                                                         tab_json(Preset::TYPE_PRINTER)}));
        else if (cmd == "presets" && msg.contains("names"))
            call("Book.onPresets", presets_state(msg["names"]));
        else if (cmd == "apply")
            apply(msg.value("name", ""));
        else if (cmd == "load_example")
            load_example(msg.value("name", ""), msg.value("model", ""));
        else if (cmd == "show_option")
            show_option(msg.value("key", ""), msg.value("type", ""), msg.value("page", ""));
        else if (cmd == "open_url") {
            // Only our own articles: the page never opens an address from anywhere else.
            const std::string url = msg.value("url", "");
            if (url.rfind("https://revo3d.pl/", 0) == 0)
                wxLaunchDefaultBrowser(from_u8(url));
        }
    }

    // Which of the catalog's presets exist and fit the selected printer, and which one is selected.
    static nlohmann::json presets_state(const nlohmann::json& names)
    {
        const PresetCollection& prints = wxGetApp().preset_bundle->prints;
        nlohmann::json          state  = nlohmann::json::object();
        for (const auto& n : names) {
            if (!n.is_string())
                continue;
            const Preset* p = prints.find_preset(n.get<std::string>(), false);
            state[n.get<std::string>()] = !p ? "missing" : (p->is_compatible && p->is_visible ? "ok" : "incompatible");
        }
        return {{"state", state}, {"selected", prints.get_selected_preset_name()}};
    }

    void apply(const std::string& name)
    {
        const PresetCollection& prints = wxGetApp().preset_bundle->prints;
        const Preset*           p      = prints.find_preset(name, false);
        Tab*                    tab    = wxGetApp().get_tab(Preset::TYPE_PRINT);
        if (!p || !tab || !p->is_compatible || !p->is_visible) {
            call("Book.onApplied", {{"name", name}, {"ok", false}});
            return;
        }
        tab->select_preset(name);
        const bool ok = prints.get_selected_preset_name() == name;
        call("Book.onApplied", {{"name", name}, {"ok", ok}});
        if (ok)
            wxGetApp().mainframe->select_tab(wxString(TAB_ID_PREPARE));
    }

    // Selects the preset and puts its sample model (resources/revo_models/<id>.stl) on the plate. Only
    // the mesh is loaded, never a config: the preset decides the settings.
    void load_example(const std::string& name, const std::string& model)
    {
        apply(name);
        if (wxGetApp().preset_bundle->prints.get_selected_preset_name() != name)
            return;
        // A plain file name from our own catalog: no path separators reach the file system.
        if (model.empty() || model.find_first_of("/\\.") != std::string::npos)
            return;
        const boost::filesystem::path stl = boost::filesystem::path(resources_dir()) / "revo_models" / (model + ".stl");
        if (boost::filesystem::exists(stl))
            wxGetApp().plater()->load_files(std::vector<boost::filesystem::path>{stl}, LoadStrategy::LoadModel);
    }

    static void show_option(const std::string& key, const std::string& type, const std::string& page)
    {
        const Preset::Type t = type == "print" ? Preset::TYPE_PRINT : type == "filament" ? Preset::TYPE_FILAMENT : Preset::TYPE_PRINTER;
        if (key.empty())
            return;
        // The settings live beside the plate: Prepare first, then the option's page.
        wxGetApp().mainframe->select_tab(wxString(TAB_ID_PREPARE));
        wxGetApp().sidebar().jump_to_option(key, t, from_u8(page).ToStdWstring());
    }

    std::string m_view;
    wxWebView*  m_browser{nullptr};
};

} // namespace

wxPanel* create_book_page(wxWindow* parent, const std::string& view) { return new BookPanel(parent, view); }

} // namespace Slic3r::GUI::Revo
