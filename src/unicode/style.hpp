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
#include <string>
#include <string_view>

namespace SAVi::Unicode {

struct TextStyle {
    std::wstring font_family = L"Segoe UI";
    std::wstring locale = L"en-us";
    float font_size = 18.0f;
    float max_width = 1024.0f;
    float max_height = 512.0f;
    float shadow_offset = 1.0f;
    float line_height = 0;
    float baseline = 0;
    float tab_stop_px = 0;
    unsigned font_weight = 400;
    U32 shadow_argb = 0xff000000u;
    bool wrap = false;
    bool centered = false;
    bool italic = false;
    bool outline = false;
    bool hit_testing = false;

    bool operator==(const TextStyle&) const = default;
};

TextStyle make_edit_style(std::wstring_view family, int logical_height, unsigned weight, bool italic, const std::wstring& locale);

} // namespace SAVi::Unicode
