#include "GLGizmoZones.hpp"

#include "libslic3r/Color.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/TriangleSelector.hpp"
#include "libslic3r/Format/bbs_3mf.hpp"

#include "slic3r/GUI/3DScene.hpp"
#include "slic3r/GUI/Event.hpp"
#include "slic3r/GUI/GLCanvas3D.hpp"
#include "slic3r/GUI/GUI.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/GUI_ObjectList.hpp"
#include "slic3r/GUI/GUI_Utils.hpp"
#include "slic3r/GUI/ImGuiWrapper.hpp"
#include "slic3r/GUI/Plater.hpp"
#include "slic3r/GUI/Gizmos/GLGizmoBase.hpp"
#include "slic3r/GUI/Gizmos/GLGizmosManager.hpp"
#include "slic3r/Utils/UndoRedo.hpp"
#include "GLGizmoUtils.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

#include <glad/gl.h>
#include <imgui.h>
#include <wx/busycursor.h>

namespace Slic3r::GUI {

namespace {
// One colour per palette slot: warm for the first (reinforced by default), cool for the second (lightweight), then
// distinct hues.
const std::array<ColorRGBA, ZONE_PAINT_SLOTS> ZONE_COLORS = {{
    {1.f, 0.55f, 0.15f, 1.f}, {0.35f, 0.75f, 1.f, 1.f}, {0.9f, 0.25f, 0.3f, 1.f}, {0.4f, 0.85f, 0.4f, 1.f},
    {0.7f, 0.45f, 0.95f, 1.f}, {0.95f, 0.85f, 0.25f, 1.f}, {0.2f, 0.75f, 0.7f, 1.f}, {0.95f, 0.5f, 0.75f, 1.f},
}};
} // namespace

GLGizmoZones::GLGizmoZones(GLCanvas3D& parent, const std::string& icon_filename, unsigned int sprite_id)
    : GLGizmoPainterBase(parent, icon_filename, sprite_id), m_current_tool(ImGui::CircleButtonIcon)
{}

bool GLGizmoZones::on_init()
{
    const wxString ctrl  = GUI::shortkey_ctrl_prefix();
    const wxString shift = GUI::shortkey_shift_prefix();

    m_desc["cursor_size"] = _L("Brush size");
    m_desc["tool_type"]   = _L("Tool type");
    m_desc["paint"]       = _L("Paint the selected zone");
    m_desc["remove"]      = _L("Erase");
    m_desc["remove_all"]  = _L("Erase all");

    m_shortcuts = {
        {_L("Left mouse button"),         m_desc["paint"]},
        {_L("Right mouse button"),        m_desc["remove"]},
        {shift + _L("Left mouse button"), m_desc["remove"]},
        {ctrl + _L("Mouse wheel"),        m_desc["cursor_size"]}
    };
    return true;
}

std::string GLGizmoZones::on_get_name() const
{
    return _u8L("Zone painting");
}

void GLGizmoZones::on_shutdown()
{
    m_parent.toggle_model_objects_visibility(true);
}

void GLGizmoZones::render_painter_gizmo()
{
    const Selection& selection = m_parent.get_selection();

    glsafe(::glEnable(GL_BLEND));
    glsafe(::glEnable(GL_DEPTH_TEST));

    render_triangles(selection);

    m_c->object_clipper()->render_cut();
    m_c->instances_hider()->render_cut();
    render_cursor();

    glsafe(::glDisable(GL_BLEND));
}

bool GLGizmoZones::on_tool_shortcut(Shortcut shortcut)
{
    switch (shortcut) {
    case Shortcut::PaintToolSphere: m_current_tool = ImGui::SphereButtonIcon; break;
    case Shortcut::PaintToolCircle: m_current_tool = ImGui::CircleButtonIcon; break;
    default: return false;
    }
    return true;
}

void GLGizmoZones::on_render_input_window(float x, float y, float bottom_limit)
{
    const ModelObject* mo = m_c->selection_info()->model_object();
    if (! mo)
        return;

    float scale = m_parent.get_scale();
#ifdef WIN32
    int dpi = get_dpi_for_window(wxGetApp().GetTopWindow());
    scale *= (float) dpi / (float) DPI_DEFAULT;
#endif // WIN32

    const float approx_height = m_imgui->scaled(14.5f);
    y = std::min(y, bottom_limit - approx_height);
#if BBS_TOOLBAR_ON_TOP
    GizmoImguiSetNextWIndowPos(x, y, ImGuiCond_Always, 0.0f, 0.0f);
#else
    GizmoImguiSetNextWIndowPos(x, y, ImGuiCond_Always, 1.0f, 0.0f);
#endif

    ImGuiWrapper::push_toolbar_style(m_parent.get_scale());
    const float f_scale = m_parent.get_gizmos_manager().get_layout_scale();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f, 4.0f * f_scale));

    GizmoImguiBegin(get_name(), ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar);

    const float space_size              = m_imgui->get_style_scaling() * 8;
    const float sliders_left_width      = m_imgui->calc_text_size(m_desc.at("cursor_size")).x + m_imgui->scaled(1.f);
    const float empty_button_width      = m_imgui->calc_button_size("").x;
    const float slider_icon_width       = m_imgui->get_slider_icon_size().x;
    const float sliders_width           = m_imgui->scaled(7.0f);
    const float drag_left_width         = ImGui::GetStyle().WindowPadding.x + sliders_width - space_size;
    const float max_tooltip_width       = ImGui::GetFontSize() * 20.0f;

    // Palette: one row per zone, its colour selects it; the temperature change and the flow are edited in place and
    // stored in the object's settings.
    const std::vector<int> temperatures = zone_values("zone_paint_temperatures");
    const std::vector<int> flows        = zone_values("zone_paint_flows");
    ImGui::AlignTextToFramePadding();
    m_imgui->text(_L("Zone"));
    ImGui::SameLine(m_imgui->scaled(4.f));
    m_imgui->text(_L("Temperature"));
    ImGui::SameLine(m_imgui->scaled(9.f));
    m_imgui->text(_L("Flow"));
    for (int slot = 1; slot <= ZONE_PAINT_SLOTS; ++slot) {
        ImGui::PushID(slot);
        const bool selected = m_slot == slot;
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, selected ? 2.f : 0.f);
        ImGui::PushStyleColor(ImGuiCol_Border, ImGuiWrapper::COL_ORCA);
        if (ImGui::ColorButton("##slot", ImGuiWrapper::to_ImVec4(ZONE_COLORS[slot - 1]), ImGuiColorEditFlags_NoTooltip,
                               ImVec2(m_imgui->scaled(2.5f), ImGui::GetFrameHeight())))
            m_slot = slot;
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        ImGui::SameLine(m_imgui->scaled(4.f));
        ImGui::PushItemWidth(m_imgui->scaled(4.5f));
        int t = slot - 1 < int(temperatures.size()) ? temperatures[slot - 1] : 0;
        if (ImGui::InputInt("##t", &t, 1, 5, ImGuiInputTextFlags_EnterReturnsTrue))
            set_zone_value("zone_paint_temperatures", slot, std::clamp(t, -50, 50));
        ImGui::SameLine(m_imgui->scaled(9.f));
        int f = slot - 1 < int(flows.size()) ? flows[slot - 1] : 100;
        if (ImGui::InputInt("##f", &f, 5, 10, ImGuiInputTextFlags_EnterReturnsTrue))
            set_zone_value("zone_paint_flows", slot, std::clamp(f, 10, 200));
        ImGui::PopItemWidth();
        ImGui::PopID();
    }
    m_imgui->text_wrapped(_L("Temperature change in °C and flow in percent of each zone. The depth and the gradient of the zones are set in "
                             "Strength > Walls of the print settings or of this object."),
                          max_tooltip_width);
    ImGui::Separator();

    ImGui::AlignTextToFramePadding();
    m_imgui->text(m_desc.at("tool_type"));
    const std::array<wchar_t, 2> tool_ids = {ImGui::CircleButtonIcon, ImGui::SphereButtonIcon};
    const std::array<wchar_t, 2> icons    = m_is_dark_mode ? std::array<wchar_t, 2>{ImGui::CircleButtonDarkIcon, ImGui::SphereButtonDarkIcon} :
                                                             std::array<wchar_t, 2>{ImGui::CircleButtonIcon, ImGui::SphereButtonIcon};
    const std::array<wxString, 2> tool_tips = {_L("Circle"), _L("Sphere")};
    for (size_t i = 0; i < tool_ids.size(); ++i) {
        if (i != 0)
            ImGui::SameLine((empty_button_width + m_imgui->scaled(1.75f)) * i + m_imgui->scaled(1.3f));
        const bool is_active = m_current_tool == tool_ids[i];
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.f * scale);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.f * scale, 4.f * scale));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
        ImGui::PushStyleColor(ImGuiCol_Button, is_active ? ImVec4(0.f, .59f, .53f, .25f) : ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, is_active ? ImVec4(0.f, .59f, .53f, .25f) : ImVec4(.6f, .6f, .6f, .2f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, is_active ? ImVec4(0.f, .59f, .53f, .30f) : ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Border, is_active ? ImGuiWrapper::COL_ORCA : ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_BorderActive, is_active ? ImGuiWrapper::COL_ORCA : ImVec4(0, 0, 0, 0));
        const bool clicked = m_imgui->glyph_button(icons[i], ImVec2(16.f * scale, 16.f * scale));
        ImGui::PopStyleColor(6);
        ImGui::PopStyleVar(3);
        if (clicked && m_current_tool != tool_ids[i]) {
            m_current_tool = tool_ids[i];
            for (auto& triangle_selector : m_triangle_selectors) {
                triangle_selector->seed_fill_unselect_all_triangles();
                triangle_selector->request_update_render_data();
            }
        }
        if (ImGui::IsItemHovered())
            m_imgui->tooltip(tool_tips[i], max_tooltip_width);
    }

    ImGui::Dummy(ImVec2(0.0f, ImGui::GetFontSize() * 0.1));
    m_cursor_type = m_current_tool == ImGui::SphereButtonIcon ? TriangleSelector::CursorType::SPHERE : TriangleSelector::CursorType::CIRCLE;
    m_tool_type   = ToolType::BRUSH;

    ImGui::AlignTextToFramePadding();
    m_imgui->text(m_desc.at("cursor_size"));
    ImGui::SameLine(sliders_left_width);
    ImGui::PushItemWidth(sliders_width);
    m_imgui->bbl_slider_float_style("##cursor_radius", &m_cursor_radius, CursorRadiusMin, CursorRadiusMax, "%.2f", 1.0f, true);
    ImGui::SameLine(drag_left_width + sliders_left_width);
    ImGui::PushItemWidth(1.5 * slider_icon_width);
    ImGui::BBLDragFloat("##cursor_radius_input", &m_cursor_radius, 0.05f, 0.0f, 0.0f, "%.2f");

    ImGui::Separator();

    GLGizmoUtils::render_tooltip_button(m_imgui, m_parent, m_shortcuts, x, y);

    ImGui::SameLine();
    m_imgui->disabled_begin(! mo->is_zone_painted());
    if (m_imgui->button(m_desc.at("remove_all"))) {
        Plater::TakeSnapshot snapshot(wxGetApp().plater(), "Reset selection", UndoRedo::SnapshotType::GizmoAction);
        int idx = -1;
        for (ModelVolume* mv : mo->volumes)
            if (mv->is_model_part()) {
                ++idx;
                m_triangle_selectors[idx]->reset();
                m_triangle_selectors[idx]->request_update_render_data(true);
            }
        update_model_object();
        m_parent.set_as_dirty();
    }
    m_imgui->disabled_end();

    ImGui::SameLine();
    GLGizmoUtils::begin_right_aligned_buttons({_L("Done")});
    if (m_imgui->button(_L("Done")))
        m_parent.reset_all_gizmos();

    ImGui::PopStyleVar(1); // ImGuiStyleVar_FramePadding
    GizmoImguiEnd();
    ImGuiWrapper::pop_toolbar_style();
}

void GLGizmoZones::on_set_state()
{
    GLGizmoPainterBase::on_set_state();

    if (get_state() == Off) {
        ModelObject* mo = m_c->selection_info()->model_object();
        if (mo)
            Slic3r::save_object_mesh(*mo);
    }
}

void GLGizmoZones::update_model_object()
{
    bool         updated = false;
    ModelObject* mo      = m_c->selection_info()->model_object();
    int          idx     = -1;
    for (ModelVolume* mv : mo->volumes) {
        if (! mv->is_model_part())
            continue;
        ++idx;
        updated |= mv->zone_facets.set(*m_triangle_selectors[idx].get());
    }

    if (updated) {
        const ModelObjectPtrs& mos = wxGetApp().model().objects;
        wxGetApp().obj_list()->update_info_items(std::find(mos.begin(), mos.end(), mo) - mos.begin());
        m_parent.post_event(SimpleEvent(EVT_GLCANVAS_SCHEDULE_BACKGROUND_PROCESS));
    }
}

void GLGizmoZones::update_from_model_object(bool first_update)
{
    wxBusyCursor wait;

    const ModelObject* mo = m_c->selection_info()->model_object();
    m_triangle_selectors.clear();

    std::vector<ColorRGBA> ebt_colors = {GLVolume::NEUTRAL_COLOR};
    ebt_colors.insert(ebt_colors.end(), ZONE_COLORS.begin(), ZONE_COLORS.end());
    for (const ModelVolume* mv : mo->volumes) {
        if (! mv->is_model_part())
            continue;
        m_triangle_selectors.emplace_back(std::make_unique<TriangleSelectorPatch>(mv->mesh(), ebt_colors));
        // The colour table has NONE and the palette slots: a higher state in the file is reset to NONE.
        m_triangle_selectors.back()->deserialize(mv->zone_facets.get_data(), false, EnforcerBlockerType(ZONE_PAINT_SLOTS));
        m_triangle_selectors.back()->request_update_render_data();
    }
}

PainterGizmoType GLGizmoZones::get_painter_type() const
{
    return PainterGizmoType::ZONES;
}

wxString GLGizmoZones::handle_snapshot_action_name(bool shift_down, GLGizmoPainterBase::Button button_down) const
{
    if (shift_down || button_down != Button::Left)
        return _L("Remove selection");
    return _L("Paint zone");
}

std::vector<int> GLGizmoZones::zone_values(const char *key) const
{
    const ModelObject *mo = m_c->selection_info()->model_object();
    const ConfigOption *opt = mo != nullptr && mo->config.has(key) ? mo->config.option(key) :
                                                                     wxGetApp().preset_bundle->prints.get_edited_preset().config.option(key);
    std::vector<int> out;
    if (const auto *ints = dynamic_cast<const ConfigOptionInts *>(opt))
        out.assign(ints->values.begin(), ints->values.end());
    else if (const auto *percents = dynamic_cast<const ConfigOptionPercents *>(opt))
        for (double v : percents->values)
            out.push_back(int(std::lround(v)));
    out.resize(ZONE_PAINT_SLOTS, std::strcmp(key, "zone_paint_flows") == 0 ? 100 : 0);
    return out;
}

void GLGizmoZones::set_zone_value(const char *key, int slot, int value)
{
    ModelObject *mo = m_c->selection_info()->model_object();
    if (mo == nullptr)
        return;
    std::vector<int> values = zone_values(key);
    if (values[size_t(slot - 1)] == value)
        return;
    values[size_t(slot - 1)] = value;
    Plater::TakeSnapshot snapshot(wxGetApp().plater(), _u8L("Zone palette change"), UndoRedo::SnapshotType::GizmoAction);
    if (std::strcmp(key, "zone_paint_flows") == 0)
        mo->config.set_key_value(key, new ConfigOptionPercents(std::vector<double>(values.begin(), values.end())));
    else
        mo->config.set_key_value(key, new ConfigOptionInts(values));
    wxGetApp().obj_list()->object_config_options_changed({mo, nullptr});
    m_parent.post_event(SimpleEvent(EVT_GLCANVAS_SCHEDULE_BACKGROUND_PROCESS));
}

} // namespace Slic3r::GUI
