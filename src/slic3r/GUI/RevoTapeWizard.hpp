#pragma once

class wxWindow;

namespace Slic3r { namespace GUI {

// [r]evo tape of parts: a wizard that sets up a Belt series whose pieces are joined by perforated links,
// so the series leaves the belt as one tape and each piece tears off by hand.
void show_tape_wizard(wxWindow *parent);

}} // namespace Slic3r::GUI
