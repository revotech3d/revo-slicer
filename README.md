# [r]evo Slicer

The slicer for Revon 3D printers by [Revotech](https://revo3d.pl), based on OrcaSlicer (AGPL-3.0). This repository holds its full source code.

## Download

Installers are on [Releases](https://github.com/revotech3d/revo-slicer/releases):

- macOS: Apple Silicon (`.dmg`)
- Windows: x64 (`.exe`)

The installers are not signed yet. On macOS, right-click the app and choose Open on the first start; on Windows choose More info → Run anyway.

## Build it yourself

On GitHub: fork this repository, open Actions → "Revo Slicer – build" → Run workflow. The installers appear as the run's artifacts.

Locally, follow the OrcaSlicer build steps: `build_release_vs.bat` (Windows), `build_release_macos.sh` (macOS) or `build_linux.sh` (Linux).

## RevoEngine

Non-planar layers, the flat-belt toolpaths, the flow limit on curved layers and some [r]evo PathFinder features run in RevoEngine, a separate program in `revo-engine/`. The build workflow compiles it and puts it inside the installers.

## Other printers

Any Klipper printer works: add it with the printer setup wizard, or start from a Revon profile and change the bed size, nozzle and start G-code.

## Licence

[r]evo Slicer is based on OrcaSlicer and, like it, is licensed under the GNU AGPL-3.0 (`LICENSE.txt`). RevoEngine is licensed under the GNU AGPL-3.0 too (`revo-engine/LICENSE`).

Sometimes evolution. Sometimes [r]evolution.
