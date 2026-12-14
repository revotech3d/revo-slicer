#include "RevoTapeWizard.hpp"

#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/string.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "GUI_App.hpp"
#include "GUI_Utils.hpp"
#include "I18N.hpp"
#include "MainFrame.hpp"
#include "MsgDialog.hpp"
#include "Plater.hpp"
#include "Widgets/CheckBox.hpp"
#include "Widgets/ComboBox.hpp"
#include "Widgets/DialogButtons.hpp"
#include "Widgets/Label.hpp"
#include "Widgets/SpinInput.hpp"
#include "libslic3r/PresetBundle.hpp"
#include "libslic3r/PrintConfig.hpp"

namespace Slic3r { namespace GUI {

namespace {

// One kind of tape: how the pieces are joined.
struct TapeKind
{
    wxString label;
    wxString hint;
    int      links;
    double   width;
};

class TapeWizard : public DPIDialog
{
public:
    explicit TapeWizard(wxWindow *parent, const DynamicPrintConfig &cfg)
        : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Tape of parts"),
                    wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
    {
        SetBackgroundColour(*wxWHITE);
        SetFont(Label::Body_14);

        m_kinds = {{_L("Thin links"), _L("Two narrow strips. Light, small parts that should come off easily."), 2, 4.},
                   {_L("Wide links"), _L("Two wide strips. The tape holds better and can be rolled up."), 2, 10.},
                   {_L("Full-width tape"), _L("One band across the whole piece with a perforated line, like tickets on a roll."), 1, 500.}};

        auto *sizer = new wxBoxSizer(wxVERTICAL);
        auto *intro = new wxStaticText(this, wxID_ANY,
            _L("The Belt prints the pieces one after another and joins each one to the previous piece. The series leaves "
               "the belt as one tape and every piece tears off by hand along the perforation."));
        intro->Wrap(FromDIP(420));
        sizer->Add(intro, 0, wxALL, FromDIP(12));

        auto *grid = new wxFlexGridSizer(2, FromDIP(8), FromDIP(16));
        std::vector<wxString> labels;
        for (const TapeKind &k : m_kinds)
            labels.push_back(k.label);
        m_kind = new ::ComboBox(this, wxID_ANY, labels[1], wxDefaultPosition, wxSize(FromDIP(220), -1), int(labels.size()),
                                labels.data(), wxCB_READONLY);
        m_kind->SetSelection(1);
        grid->Add(new wxStaticText(this, wxID_ANY, _L("Links")), 0, wxALIGN_CENTER_VERTICAL);
        grid->Add(m_kind, 0, wxALIGN_CENTER_VERTICAL);

        m_copies = new SpinInput(this, wxEmptyString, "", wxDefaultPosition, wxSize(FromDIP(120), -1), wxSP_ARROW_KEYS, 2, 9999,
                                 std::max(2, cfg.opt_int("flat_belt_copies")));
        grid->Add(new wxStaticText(this, wxID_ANY, _L("Pieces on the tape")), 0, wxALIGN_CENTER_VERTICAL);
        grid->Add(m_copies, 0, wxALIGN_CENTER_VERTICAL);

        // The gap is also the length of a link; a short one keeps the tape compact.
        m_gap = new SpinInput(this, wxEmptyString, "", wxDefaultPosition, wxSize(FromDIP(120), -1), wxSP_ARROW_KEYS, 3, 100, 8);
        grid->Add(new wxStaticText(this, wxID_ANY, _L("Gap between pieces (mm)")), 0, wxALIGN_CENTER_VERTICAL);
        grid->Add(m_gap, 0, wxALIGN_CENTER_VERTICAL);
        sizer->Add(grid, 0, wxLEFT | wxRIGHT, FromDIP(12));

        m_hint = new wxStaticText(this, wxID_ANY, m_kinds[1].hint);
        m_hint->Wrap(FromDIP(420));
        sizer->Add(m_hint, 0, wxALL, FromDIP(12));
        m_kind->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent &e) {
            const int i = m_kind->GetSelection();
            if (i >= 0 && i < int(m_kinds.size())) {
                m_hint->SetLabel(m_kinds[i].hint);
                m_hint->Wrap(FromDIP(420));
                Layout();
            }
            e.Skip();
        });

        auto *note = new wxStaticText(this, wxID_ANY,
            _L("The gap must keep the toolhead clear of the previous piece: use a short gap only for low parts. "
               "One model on the plate; the printer repeats it, and the number of pieces can be changed while printing."));
        note->Wrap(FromDIP(420));
        note->SetForegroundColour(wxColour("#6B6B6B"));
        sizer->Add(note, 0, wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));

        auto *btns = new DialogButtons(this, {"OK", "Cancel"});
        btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
        btns->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
        sizer->Add(btns, 0, wxEXPAND);

        SetSizerAndFit(sizer);
        CenterOnParent();
        wxGetApp().UpdateDlgDarkUI(this);
    }

    const TapeKind &kind() const { return m_kinds[std::clamp(m_kind->GetSelection(), 0, int(m_kinds.size()) - 1)]; }
    int             copies() const { return m_copies->GetValue(); }
    int             gap() const { return m_gap->GetValue(); }

protected:
    void on_dpi_changed(const wxRect &) override
    {
        m_copies->Rescale();
        m_gap->Rescale();
        m_kind->Rescale();
        GetSizer()->SetSizeHints(this);
        Refresh();
    }

private:
    std::vector<TapeKind> m_kinds;
    ::ComboBox           *m_kind{nullptr};
    SpinInput            *m_copies{nullptr};
    SpinInput            *m_gap{nullptr};
    wxStaticText         *m_hint{nullptr};
};

// Fixed bed (Revon 600 / 1200): a frame of parts and a perforated brim.
class FixedBedWizard : public DPIDialog
{
public:
    explicit FixedBedWizard(wxWindow *parent, const DynamicPrintConfig &cfg)
        : DPIDialog(parent ? parent : static_cast<wxWindow *>(wxGetApp().mainframe), wxID_ANY, _L("Perforation"),
                    wxDefaultPosition, wxDefaultSize, wxCAPTION | wxCLOSE_BOX)
    {
        SetBackgroundColour(*wxWHITE);
        SetFont(Label::Body_14);
        auto *sizer = new wxBoxSizer(wxVERTICAL);
        auto  text  = [this, sizer](const wxString &t, bool grey) {
            auto *l = new wxStaticText(this, wxID_ANY, t);
            l->Wrap(FromDIP(420));
            if (grey)
                l->SetForegroundColour(wxColour("#6B6B6B"));
            sizer->Add(l, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));
        };
        auto check = [this, sizer](const wxString &label, bool value) {
            auto *row = new wxBoxSizer(wxHORIZONTAL);
            auto *cb  = new ::CheckBox(this);
            cb->SetValue(value);
            row->Add(cb, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
            row->Add(new wxStaticText(this, wxID_ANY, label), 0, wxALIGN_CENTER_VERTICAL);
            sizer->Add(row, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));
            return cb;
        };
        m_frame = check(_L("Frame of parts"), cfg.opt_bool("perforation_frame"));
        text(_L("Neighbouring parts on the plate are joined by perforated strips, like a model kit frame. The plate comes "
                "off in one piece and each part breaks off by hand. Place the parts up to 25 mm apart."), true);
        auto *row = new wxBoxSizer(wxHORIZONTAL);
        row->Add(new wxStaticText(this, wxID_ANY, _L("Frame link width (mm)")), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
        m_width = new SpinInput(this, wxEmptyString, "", wxDefaultPosition, wxSize(FromDIP(120), -1), wxSP_ARROW_KEYS, 1, 50,
                                int(std::round(cfg.opt_float("perforation_frame_width"))));
        row->Add(m_width, 0, wxALIGN_CENTER_VERTICAL);
        sizer->Add(row, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

        m_brim = check(_L("Perforated brim"), cfg.opt_bool("perforated_brim"));
        text(_L("The brim lines next to the part are printed as dashes, so the brim tears off cleanly."), true);
        text(_L("Tear-off strips and seals inside a part: add a modifier where the part should tear and turn on "
                "Perforation in its settings."), false);

        auto *btns = new DialogButtons(this, {"OK", "Cancel"});
        btns->GetOK()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_OK); });
        btns->GetCANCEL()->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
        sizer->Add(btns, 0, wxEXPAND | wxTOP, FromDIP(12));
        SetSizerAndFit(sizer);
        CenterOnParent();
        wxGetApp().UpdateDlgDarkUI(this);
    }
    bool frame() const { return m_frame->GetValue(); }
    bool brim() const { return m_brim->GetValue(); }
    int  width() const { return m_width->GetValue(); }

protected:
    void on_dpi_changed(const wxRect &) override
    {
        m_width->Rescale();
        GetSizer()->SetSizeHints(this);
        Refresh();
    }

private:
    ::CheckBox *m_frame{nullptr};
    ::CheckBox *m_brim{nullptr};
    SpinInput  *m_width{nullptr};
};

} // namespace

void show_tape_wizard(wxWindow *parent)
{
    PresetBundle *bundle = wxGetApp().preset_bundle;
    const auto   *belt   = bundle->printers.get_edited_preset().config.option<ConfigOptionBool>("flat_belt");
    if (belt == nullptr || !belt->value) {
        // Revon 600 / 1200: no continuous print, the fixed-bed functions instead.
        const DynamicPrintConfig &pc = bundle->prints.get_edited_preset().config;
        FixedBedWizard dlg(parent, pc);
        if (dlg.ShowModal() != wxID_OK)
            return;
        const bool   frame = dlg.frame(), brim = dlg.brim();
        const double width = dlg.width();
        const double brim_width = pc.opt_float("brim_width");
        wxGetApp().plater()->apply_print_config([frame, brim, width, brim_width](DynamicPrintConfig &cfg) {
            cfg.set_key_value("perforation_frame", new ConfigOptionBool(frame));
            cfg.set_key_value("perforation_frame_width", new ConfigOptionFloat(width));
            cfg.set_key_value("perforated_brim", new ConfigOptionBool(brim));
            if (frame)
                cfg.set_key_value("print_sequence", new ConfigOptionEnum<PrintSequence>(PrintSequence::ByLayer));
            if (brim) {
                cfg.set_key_value("brim_type", new ConfigOptionEnum<BrimType>(btOuterOnly));
                cfg.set_key_value("brim_width", new ConfigOptionFloat(std::max(brim_width, 5.)));
            }
        });
        return;
    }
    TapeWizard dlg(parent, bundle->prints.get_edited_preset().config);
    if (dlg.ShowModal() != wxID_OK)
        return;
    const TapeKind kind   = dlg.kind();
    const int      copies = dlg.copies();
    const double   gap    = dlg.gap();
    wxGetApp().plater()->apply_print_config([kind, copies, gap](DynamicPrintConfig &cfg) {
        cfg.set_key_value("flat_belt_mode", new ConfigOptionEnum<FlatBeltMode>(FlatBeltMode::Sequential));
        cfg.set_key_value("print_sequence", new ConfigOptionEnum<PrintSequence>(PrintSequence::ByObject));
        cfg.set_key_value("flat_belt_copies", new ConfigOptionInt(copies));
        cfg.set_key_value("flat_belt_object_gap", new ConfigOptionFloat(gap));
        cfg.set_key_value("flat_belt_perforation", new ConfigOptionBool(true));
        cfg.set_key_value("flat_belt_perforation_links", new ConfigOptionInt(kind.links));
        cfg.set_key_value("flat_belt_perforation_width", new ConfigOptionFloat(kind.width));
    });
}

}} // namespace Slic3r::GUI
