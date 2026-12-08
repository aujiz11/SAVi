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

#include <windows.h>

#include <string>

namespace SAVi::Config {

// Unicode configuration

struct Options {
    bool enabled = true;
    bool labels = true;
    bool chat = true;
    bool input = true;
    bool dialog = true;

    std::wstring locale = L"en-us";
};

Options read_options(HINSTANCE module);
void log_configuration(const Options& options) noexcept;

} // namespace SAVi::Config
