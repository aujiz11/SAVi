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

namespace SAVi {
    // Deferred initialization, never called from DllMain
    // Active state has process lifetime
    void initialize(HINSTANCE module) noexcept;
} // namespace SAVi
