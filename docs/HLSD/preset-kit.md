# PRESET KIT

The Process tab holds over 300 settings. An example preset made for one shape (a vase, a funnel, a bracket)
changes only a handful of them, and a beginner cannot tell which. PRESET KIT shows the process settings of such a
preset as two pages: **PRESET KIT**, the settings that change the result for that shape in groups (Spiral vase,
Quality, Speed, First layer…), and **Others**, a short list of optional ones. The button beside the save and delete
buttons switches to all settings and back; the choice is kept in the app config (`revo_kit_view`).

## Kit files

`resources/revo_kits/<preset name>.json`:

```json
{
  "preset": "0.20mm Example Vase @Revon",
  "kit": [{"group": "vase", "keys": ["spiral_mode", "bottom_shell_layers"]}],
  "others": ["seam_position"],
  "nozzle": {"layer_height": 70}
}
```

A kit is not a key of the preset: unknown preset keys are dropped on load, and a separate file keeps the profile
format and old projects unchanged. The files live outside the vendor folder, whose unindexed files the profile
tools remove. Keys the slicer does not know are left out of the view, so a kit written for a newer version still
loads. The example presets and the Standard presets of every nozzle have kits. A user preset inheriting one of them keeps its kit; any other preset shows the full pages.

## Pages

`TabPrint::update_kit` runs whenever the process or the printer preset is loaded. With a kit shown, the full pages
wait in `m_pages_full` and the kit pages are built in their place, the way the printer tab swaps its FFF and SLA
pages. Each option sits on one page only, so enabling and disabling fields, search and the modified marks work
unchanged. Kit options are shown in every settings mode: the preset chose them. Object, part and plate settings
never show a kit.

## Values relative to the nozzle

`nozzle` gives a value as a percent of the nozzle diameter. For the selected printer the value is rounded to
0.02 mm, held between the printer's minimum and maximum layer height, and written into the system preset in memory
and into its edited copy, unless the user typed over it. One preset then fits every nozzle, and changing the
nozzle does not mark the preset modified. A user preset keeps its own values.
