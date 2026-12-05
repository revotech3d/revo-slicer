#include "Notebook.hpp"

//#ifdef _WIN32

#include "I18N.hpp"
#include "GUI_App.hpp"
#include "wxExtensions.hpp"
#include "Widgets/Button.hpp"
#include "Widgets/Label.hpp"
#include <wx/stattext.h>
#include <initializer_list>

//BBS set font size

#include <wx/bookctrl.h>
#include <wx/statbmp.h>
#include <wx/cursor.h>
#include <cmath>
#include <cstddef>
#include <utility>
#include <string>
#include <algorithm>
#include <wx/button.h>
#include <wx/colour.h>
#include <wx/dcclient.h>
#include <wx/event.h>
#include <wx/gdicmn.h>
#include <wx/sizer.h>
#include <wx/window.h>

wxDEFINE_EVENT(wxCUSTOMEVT_NOTEBOOK_SEL_CHANGED, wxCommandEvent);

ButtonsListCtrl::ButtonsListCtrl(wxWindow *parent, wxBoxSizer* side_tools) :
    wxControl(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE | wxTAB_TRAVERSAL)
{
#ifdef __WINDOWS__
    SetDoubleBuffered(true);
#endif //__WINDOWS__

    wxColour default_btn_bg;
#ifdef __APPLE__
    default_btn_bg = wxColour("#3B4446"); // Gradient #414B4E
#else
    default_btn_bg = wxColour("#2D2D30"); // Gradient #414B4E
#endif

   
    SetBackgroundColour(default_btn_bg);

    int em = em_unit(this);// Slic3r::GUI::wxGetApp().em_unit();
    // BBS: no gap
    m_btn_margin = 0; // std::lround(0.3 * em);
    m_line_margin = std::lround(0.1 * em);

    m_sizer = new wxBoxSizer(wxHORIZONTAL);
    this->SetSizer(m_sizer);

    // [r]evo: logo [r]evo na początku górnego paska (krój z revo3d.pl)
    if (side_tools != NULL) {
        // [r]evo: duże logo; kliknięcie = ekran startowy (Home), osobny przycisk domku jest ukryty
        // Logo jako przycisk: tło jak zakładka (granat gdy aktywny ekran startowy, podświetlenie pod kursorem) + podpis HOME
        m_revo_home = new wxPanel(this, wxID_ANY);
        m_revo_home->SetBackgroundColour(GetBackgroundColour());
        auto* logo = new wxStaticBitmap(m_revo_home, wxID_ANY, create_scaled_bitmap("revo_topbar_logo", this, 30));
        auto* cap  = new wxStaticText(m_revo_home, wxID_ANY, ::Label::Spaced(_L("Home")));
        cap->SetForegroundColour(wxColour(154, 164, 178));
        cap->SetFont(::Label::Body_10);
        auto* hs = new wxBoxSizer(wxHORIZONTAL);
        hs->Add(logo, 0, wxALIGN_CENTER_VERTICAL | wxALL, FromDIP(6));
        hs->Add(cap, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
        m_revo_home->SetSizer(hs);
        auto go_home = [this](wxMouseEvent&) {
            for (size_t i = 0; i < m_pageButtons.size(); ++i)
                if (m_pageLabels[i].empty()) {
                    wxCommandEvent evt(wxCUSTOMEVT_NOTEBOOK_SEL_CHANGED);
                    evt.SetId(int(i));
                    wxPostEvent(this->GetParent(), evt);
                    break;
                }
        };
        auto hover = [this](bool in) {
            const bool home = m_selection >= 0 && m_selection < int(m_pageLabels.size()) && m_pageLabels[m_selection].empty();
            m_revo_home->SetBackgroundColour(home ? wxColour(16, 33, 58) : in ? wxColour(22, 30, 42) : GetBackgroundColour());
            m_revo_home->Refresh();
        };
        for (wxWindow* w : std::initializer_list<wxWindow*>{m_revo_home, logo, cap}) {
            w->SetCursor(wxCursor(wxCURSOR_HAND));
            w->SetToolTip(_L("Home"));
            w->Bind(wxEVT_LEFT_UP, go_home);
            w->Bind(wxEVT_ENTER_WINDOW, [hover](wxMouseEvent&) { hover(true); });
            w->Bind(wxEVT_LEAVE_WINDOW, [hover](wxMouseEvent&) { hover(false); });
        }
        m_sizer->Add(m_revo_home, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(10));
    }
    m_buttons_sizer = new wxFlexGridSizer(1, m_btn_margin, m_btn_margin);
    if (side_tools != NULL)
        m_sizer->AddStretchSpacer(1); // [r]evo: zakładki na środku paska
    m_sizer->Add(m_buttons_sizer, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxBOTTOM, m_btn_margin);

    if (side_tools != NULL) {
        m_sizer->AddStretchSpacer(1);
        for (size_t idx = 0; idx < side_tools->GetItemCount(); idx++) {
            wxSizerItem* item = side_tools->GetItem(idx);
            wxWindow* item_win = item->GetWindow();
            if (item_win) {
                item_win->Reparent(this);
            }
        }
        m_sizer->Add(side_tools, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, m_btn_margin);
    }

    // BBS: disable custom paint
    //this->Bind(wxEVT_PAINT, &ButtonsListCtrl::OnPaint, this);
    Bind(wxEVT_SYS_COLOUR_CHANGED, [](auto& e){
    });
}

void ButtonsListCtrl::OnPaint(wxPaintEvent&)
{
    //Slic3r::GUI::wxGetApp().UpdateDarkUI(this);
    const wxSize sz = GetSize();
    wxPaintDC dc(this);

    if (m_selection < 0 || m_selection >= (int)m_pageButtons.size())
        return;

    wxColour selected_btn_bg("#1F8EEA");
    wxColour default_btn_bg("#3B4446"); // Gradient #414B4E
    const wxColour& btn_marker_color = Slic3r::GUI::wxGetApp().get_color_hovered_btn_label();

    // highlight selected notebook button

    for (int idx = 0; idx < int(m_pageButtons.size()); idx++) {
        Button* btn = m_pageButtons[idx];

        btn->SetBackgroundColor(idx == m_selection ? selected_btn_bg : default_btn_bg);

        wxPoint pos = btn->GetPosition();
        wxSize size = btn->GetSize();
        const wxColour& clr = idx == m_selection ? btn_marker_color : default_btn_bg;
        dc.SetPen(clr);
        dc.SetBrush(clr);
        dc.DrawRectangle(pos.x, pos.y + size.y, size.x, sz.y - size.y);
    }
    // [r]evo: "|" in the gap between the [r]evo tabs and the rest
    if (m_group_break > 0 && m_group_break < int(m_pageButtons.size())) {
        const Button *btn = m_pageButtons[m_group_break];
        const int     gap = 3 * em_unit(this);
        dc.SetFont(GetFont());
        dc.SetTextForeground(wxColour("#868E97"));
        const wxSize ts = dc.GetTextExtent("|");
        dc.DrawText("|", btn->GetPosition().x - gap / 2 - ts.x / 2, btn->GetPosition().y + (btn->GetSize().y - ts.y) / 2);
    }
    // Draw orange bottom line

    dc.SetPen(btn_marker_color);
    dc.SetBrush(btn_marker_color);
    dc.DrawRectangle(1, sz.y - m_line_margin, sz.x, m_line_margin);
}

void ButtonsListCtrl::UpdateMode()
{
    //m_mode_sizer->SetMode(Slic3r::GUI::wxGetApp().get_mode());
}

void ButtonsListCtrl::Rescale()
{
    //m_mode_sizer->msw_rescale();
    int em = em_unit(this);
    for (Button* btn : m_pageButtons) {
        //BBS
        btn->SetMinSize({(btn->GetLabel().empty() ? 40 : 132) * em / 10, 36 * em / 10});
        btn->Rescale();
    }

    // BBS: no gap
    //m_btn_margin = std::lround(0.3 * em);
    //m_line_margin = std::lround(0.1 * em);
    //m_buttons_sizer->SetVGap(m_btn_margin);
    //m_buttons_sizer->SetHGap(m_btn_margin);

    m_sizer->Layout();
}

// [r]evo: napis zakładki rozstrzelonymi wielkimi literami (cienka spacja między znakami)
static wxString revo_tab_label(const wxString& text)
{
    wxString       sp;
    const wxString up = text.Upper();
    for (size_t i = 0; i < up.length(); ++i)
        sp += (i ? wxString(wxUniChar(0x2009)) : wxString()) + up[i];
    return sp;
}

void ButtonsListCtrl::SetSelection(int sel)
{
    if (m_selection == sel && sel >= 0 && sel < static_cast<int>(m_pageButtons.size()))
        return;
    // BBS: change button color
    wxColour selected_btn_bg("#3D8BEA");    // Gradient #3D8BEA
    if (m_selection >= 0 && m_selection < static_cast<int>(m_pageButtons.size())) {
        StateColor bg_color = StateColor(
        std::pair{wxColour(22, 30, 42), (int) StateColor::Hovered},     // [r]evo: ciemny granat przy najechaniu
        std::pair{wxColour(59, 68, 70), (int) StateColor::Normal});
        m_pageButtons[m_selection]->SetBackgroundColor(bg_color);
        StateColor text_color = StateColor(
        std::pair{wxColour(254,254, 254), (int) StateColor::Hovered},
        std::pair{wxColour(154, 164, 178), (int) StateColor::Normal}    // [r]evo: niewybrana zakładka przygaszona
        );
        m_pageButtons[m_selection]->SetTextColor(text_color);
    }

    if (sel < 0 || sel >= static_cast<int>(m_pageButtons.size())) {
        m_selection = -1;
        Refresh();
        return;
    }

    m_selection = sel;
    if (m_revo_home) { // [r]evo: logo podświetlone, gdy aktywny jest ekran startowy
        m_revo_home->SetBackgroundColour(m_pageLabels[sel].empty() ? wxColour(16, 33, 58) : GetBackgroundColour());
        m_revo_home->Refresh();
    }

    // [r]evo: wybrana zakładka – granatowe tło zamiast pełnego koloru akcentu
    StateColor bg_color = StateColor(
        std::pair{wxColour(22, 40, 68), (int) StateColor::Hovered},
        std::pair{wxColour(16, 33, 58), (int) StateColor::Normal});
    m_pageButtons[m_selection]->SetBackgroundColor(bg_color);

    StateColor text_color = StateColor(
        std::pair{wxColour(254, 254, 254), (int) StateColor::Normal}
        );
    m_pageButtons[m_selection]->SetTextColor(text_color);
    
    Refresh();
}

bool ButtonsListCtrl::InsertPage(size_t n, const wxString &text, bool bSelect /* = false*/, const std::string &bmp_name /* = ""*/, const wxBitmap &bmp /* = wxNullBitmap */)
{
    Button * btn = new Button(this, text, bmp_name, wxNO_BORDER);
    btn->SetCornerRadius(0);

    if (bmp_name.empty() && bmp.IsOk())
        btn->SetIcon(bmp);

    // The label no longer carries a leading space, so widen the icon<->text gap to keep the
    // original spacing between a tab's icon and its caption.
    {
        wxClientDC dc(btn);
        dc.SetFont(btn->GetFont());
        int space_w = 0;
        dc.GetTextExtent(" ", &space_w, nullptr);
        btn->SetIconSpacing(5 + space_w);
    }

    int em = em_unit(this);
    //BBS set size for button
    btn->SetMinSize({(text.empty() ? 40 : 150) * em / 10, 36 * em / 10});

    StateColor bg_color = StateColor(
        std::pair{wxColour(22, 30, 42), (int) StateColor::Hovered},     // [r]evo: ciemny granat przy najechaniu
        std::pair{wxColour(59, 68, 70), (int) StateColor::Normal});

    btn->SetBackgroundColor(bg_color);
    StateColor text_color = StateColor(
        std::pair{wxColour(254,254, 254), (int) StateColor::Hovered},
        std::pair{wxColour(154, 164, 178), (int) StateColor::Normal});
    btn->SetTextColor(text_color);
    // [r]evo: napis zakładki rozstrzelonymi wielkimi literami (styl ekranu startowego); m_pageLabels zostaje bez zmian
    btn->SetLabel(revo_tab_label(text));
    btn->Bind(wxEVT_BUTTON, [this, btn](wxCommandEvent& event) {
        if (auto it = std::find(m_pageButtons.begin(), m_pageButtons.end(), btn); it != m_pageButtons.end()) {
            auto sel = it - m_pageButtons.begin();
            //do it later
            //SetSelection(sel);
            
            wxCommandEvent evt = wxCommandEvent(wxCUSTOMEVT_NOTEBOOK_SEL_CHANGED);
            evt.SetId(sel);
            wxPostEvent(this->GetParent(), evt);
        }
    });
    Slic3r::GUI::wxGetApp().UpdateDarkUI(btn);
    m_pageButtons.insert(m_pageButtons.begin() + n, btn);
    m_pageLabels.insert(m_pageLabels.begin() + n, text); // ORCA
    m_pageIcons.insert(m_pageIcons.begin() + n, bmp_name);
    m_buttons_sizer->Insert(n, new wxSizerItem(btn));
    if (text.empty() && bmp_name.find("home") != std::string::npos)
        btn->Hide(); // [r]evo: Home pod logo
    if (bmp_name == "tab_auxiliary_active")
        btn->Hide(); // [r]evo: zakładka Project (opis projektu do publikacji w MakerWorld) nie jest używana
    m_buttons_sizer->SetCols(m_buttons_sizer->GetCols() + 1);
    if (m_group_break >= int(n))
        ++m_group_break;
    apply_group_break();
    m_sizer->Layout();
    return true;
}

void ButtonsListCtrl::SetGroupBreak(int n)
{
    m_group_break = n;
    apply_group_break();
    m_sizer->Layout();
    Refresh();
}

void ButtonsListCtrl::apply_group_break()
{
    const int gap = 3 * em_unit(this);
    for (size_t i = 0; i < m_buttons_sizer->GetItemCount(); ++i)
        if (wxSizerItem *item = m_buttons_sizer->GetItem(i)) {
            const bool brk = int(i) == m_group_break;
            item->SetFlag(brk ? wxLEFT : 0);
            item->SetBorder(brk ? gap : 0);
        }
}

void ButtonsListCtrl::RemovePage(size_t n)
{
    if (n >= m_pageButtons.size())
        return;

    if (m_selection == static_cast<int>(n))
        m_selection = -1;
    else if (m_selection > static_cast<int>(n))
        --m_selection;

    Button* btn = m_pageButtons[n];
    m_pageButtons.erase(m_pageButtons.begin() + n);
    m_pageLabels.erase(m_pageLabels.begin() + n); // ORCA
    m_pageIcons.erase(m_pageIcons.begin() + n);
    m_buttons_sizer->Remove(n);
    if (m_group_break > int(n))
        --m_group_break;
    else if (m_group_break == int(n))
        m_group_break = -1;
    apply_group_break();
#if __WXOSX__
    RemoveChild(btn);
#else
    btn->Reparent(nullptr);
#endif
    btn->Destroy();
    m_sizer->Layout();
}

bool ButtonsListCtrl::SetPageImage(size_t n, const std::string& bmp_name) const
{
    if (n >= m_pageButtons.size())
        return false;
     
    // BBS
    //return m_pageButtons[n]->SetBitmap_(bmp_name);
    ScalableBitmap bitmap(NULL, bmp_name);
    //m_pageButtons[n]->SetBitmap_(bitmap);
    return true;
}

void ButtonsListCtrl::SetPageText(size_t n, const wxString& strText)
{
    Button* btn = m_pageButtons[n];
    btn->SetLabel(revo_tab_label(strText));
    if(!strText.empty())  // ORCA
        m_pageLabels[n] = strText;
}

// ORCA
void ButtonsListCtrl::SetCompact(size_t n, bool compact)
{
    int em = em_unit(this);
    Button* btn = m_pageButtons[n];
    btn->SetMinSize({(compact ? 40 : 150) * em / 10, 36 * em / 10});
    btn->SetLabel(compact ? wxString() : revo_tab_label(m_pageLabels[n]));
}

wxString ButtonsListCtrl::GetPageText(size_t n) const
{
    Button* btn = m_pageButtons[n];
    return btn->GetLabel();
}

// ORCA
wxString ButtonsListCtrl::GetPageLabel(size_t n) const
{
    return n < m_pageLabels.size() ? m_pageLabels[n] : wxString();
}

// ORCA
void ButtonsListCtrl::SetOverflowButton(wxWindow* button)
{
    if (m_overflow_button == button)
        return;

    if (m_overflow_button != nullptr)
        m_sizer->Detach(m_overflow_button);

    m_overflow_button = button;

    if (m_overflow_button != nullptr)
        // Right after the tab buttons (index 0), ahead of any stretch spacer / side_tools.
        m_sizer->Insert(1, m_overflow_button, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxBOTTOM, m_btn_margin);

    m_sizer->Layout();
}

//#endif // _WIN32

void Notebook::Init()
{
    // We don't need any border as we don't have anything to separate the
    // page contents from.
    SetInternalBorder(0);

    // No effects by default.
    m_showEffect = m_hideEffect = wxSHOW_EFFECT_NONE;

    m_showTimeout = m_hideTimeout = 0;

    m_pageNames.clear();

    /* On Linux, Gstreamer wxMediaCtrl does not seem to get along well with
     * 32-bit X11 visuals (the overlay does not work).  Is this a wxWindows
     * bug?  Is this a Gstreamer bug?  No idea, but it is our problem ... 
     * and anyway, this transparency thing just isn't all that interesting,
     * so we just don't do it on Linux. 
     */
#ifndef __WXGTK__
    SetBackgroundStyle(wxBG_STYLE_TRANSPARENT);
#endif
}
