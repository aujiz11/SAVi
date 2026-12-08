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

#include "unicode/dialog/contracts.hpp"
#include "unicode/text.hpp"
#include <vector>

namespace SAVi::UnicodeDialog {

struct Model {
    UnicodeDialog::DialogRequest request;
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> headers;

    bool editing() const noexcept;
    bool password() const noexcept;
    static bool capture(UnicodeDialog::DialogRequest request, Model& model) noexcept;
    bool response(int selected, std::wstring_view draft, std::string& bytes) const noexcept;
};

} // namespace SAVi::UnicodeDialog
