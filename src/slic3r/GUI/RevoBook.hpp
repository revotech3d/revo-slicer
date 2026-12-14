#pragma once
// [r]evo Book: the PRESETS and MANUAL tabs. One web page (resources/web/book) shows both: the catalog of example
// presets with what each one is for and the functions it turns on, the chapters on the slicer's own features, and
// the manual of every setting. The manual is not written by hand: the slicer sends the pages, groups and options of
// its settings tabs as they are built, translated into the UI language, so it lists every setting the slicer has,
// in the order of the tabs, split into beginner and pro by each option's mode.

#include <string>

class wxPanel;
class wxWindow;

namespace Slic3r::GUI::Revo {

// view: "presets" or "manual".
wxPanel* create_book_page(wxWindow* parent, const std::string& view);

// Shows the MANUAL tab at the chapter `id` of the book (e.g. "bonding-calib").
void open_book_chapter(const std::string& id);

} // namespace Slic3r::GUI::Revo
