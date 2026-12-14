// Copyright (c) 2026 Revotech Sp. z o.o. Licensed under the GNU AGPL-3.0, see LICENSE.
#pragma once

#include <string>

namespace revo {

struct Licence
{
    bool        ok = false;
    std::string holder, message;
};

// licencja.json in the user's RevoEngine folder (Application Support / %APPDATA% / ~/.config), next to the engine,
// or REVO_ENGINE_LICENCE: {"payload": "...", "signature": "..."} signed by
// Revotech, payload {"v":1,"typ":"revo-engine","klient":"...","wygasa":"YYYY-MM-DD"} (wygasa optional). Without
// one the engine runs in full.
Licence check_licence(const std::string &engine_dir);

} // namespace revo
