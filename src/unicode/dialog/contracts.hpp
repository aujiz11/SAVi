/*
 * SAVi - An ASI add-on for San Andreas Multiplayer
 * https://github.com/aujiz11/SAVi
 *
 * Copyright (c) 2026 Le Tuan Kiet (Aujiz)
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * You may redistribute and modify this file under the terms of the
 * GNU General Public License, version 2. See LICENSE for the full terms.
*/

#pragma once

#include "common/types.hpp"
#include <array>
#include <string>

namespace SAVi::UnicodeDialog {

inline constexpr Size byte_limit = 128;

// Text is owned, owner is an opaque borrowed native identity.
struct DialogRequest {
    void* owner = nullptr;
    int id = -1;
    int style = 0;
    bool server_side = false;
    std::string caption, body, button1, button2;
};

struct DialogLayout {
    int width = 0;
    int height = 0;
    int button_width = 100;
    int body_height = 0;
    int header_height = 0;
    std::array<int, 4> column_widths{};
};

struct DialogResponse {
    int id = -1;
    int selected_row = -1;
    char button = 0;
    U64 generation = 0;
    std::string bytes;
};

} // namespace SAVi::UnicodeDialog
