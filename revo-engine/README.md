# [r]evo engine

Zamknięty moduł Revotech. Osobny program uruchamiany przez [r]evo Slicer po cięciu:
`revo-engine <plik.gcode>` – poprawia G-code w miejscu. Ustawienia czyta z bloku konfiguracji na końcu G-code.

Własność Revotech Sp. z o.o. Nie publikować.

Budowanie: `cmake -S . -B build && cmake --build build`
Instalacja: plik wykonywalny w `<katalog danych slicera>/revo-engine/revo-engine[.exe]` albo ścieżka w zmiennej `REVO_ENGINE`.

Moduły: adaptive-temperature, motor-resonance.
