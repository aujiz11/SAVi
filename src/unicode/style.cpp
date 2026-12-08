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

#include "unicode/style.hpp"

#include <cstdlib>

namespace SAVi::Unicode {

TextStyle make_edit_style(std::wstring_view family, int logical_height, unsigned weight, bool italic, const std::wstring& locale) {
    TextStyle style;
    style.font_family = family;
    style.font_size = static_cast<float>(std::abs(logical_height));
    style.font_weight = weight;
    style.italic = italic;
    style.locale = locale;
    style.shadow_offset = 0;
    style.max_width = 16380;
    style.max_height = 256;
    style.hit_testing = true;
    return style;
}

} // namespace SAVi::Unicode
