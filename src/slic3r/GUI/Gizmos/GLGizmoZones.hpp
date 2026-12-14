#ifndef slic3r_GLGizmoZones_hpp_
#define slic3r_GLGizmoZones_hpp_

#include "GLGizmoPainterBase.hpp"

#include "slic3r/GUI/I18N.hpp"
#include "slic3r/GUI/Shortcuts.hpp"
#include "libslic3r/TriangleSelector.hpp"

#include <map>
#include <string>
#include <utility>
#include <vector>
#include <wx/string.h>

namespace Slic3r::GUI {

// [r]evo zone brush: paints zones from a palette of ZONE_PAINT_SLOTS, each printed with its own nozzle temperature
// change and flow (zone_paint_temperatures / zone_paint_flows, edited in the palette and stored in the object's
// settings). The left mouse button paints the selected zone, the right one erases.
class GLGizmoZones : public GLGizmoPainterBase
{
public:
    GLGizmoZones(GLCanvas3D& parent, const std::string& icon_filename, unsigned int sprite_id);

    void render_painter_gizmo() override;
    bool on_tool_shortcut(Shortcut shortcut) override;

protected:
    void        on_set_state() override;
    void        on_render_input_window(float x, float y, float bottom_limit) override;
    std::string on_get_name() const override;
    PainterGizmoType get_painter_type() const override;

    wxString handle_snapshot_action_name(bool shift_down, Button button_down) const override;

    std::string get_gizmo_entering_text() const override { return _u8L("Entering zone painting"); }
    std::string get_gizmo_leaving_text() const override { return _u8L("Leaving zone painting"); }
    std::string get_action_snapshot_name() const override { return _u8L("Zone painting editing"); }

    EnforcerBlockerType get_left_button_state_type() const override { return EnforcerBlockerType(m_slot); }
    EnforcerBlockerType get_right_button_state_type() const override { return EnforcerBlockerType::NONE; }

    wchar_t m_current_tool = 0;
    int     m_slot         = 1; // selected palette slot, 1-based

private:
    bool on_init() override;

    void update_model_object() override;
    void update_from_model_object(bool first_update = false) override;

    void on_opening() override {}

    // Palette values of the selected object: its own settings, else the print preset's.
    std::vector<int> zone_values(const char *key) const;
    void             set_zone_value(const char *key, int slot, int value);
    void on_shutdown() override;

    std::map<std::string, wxString>            m_desc;
    std::vector<std::pair<wxString, wxString>> m_shortcuts;
};

} // namespace Slic3r::GUI

#endif // slic3r_GLGizmoZones_hpp_
