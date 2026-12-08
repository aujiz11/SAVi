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

#include "runtime.hpp"

#include <windows.h>

#if !defined(_WIN32) || !defined(_MSC_VER) || !defined(_M_IX86) || defined(__clang__)
#error SAVi requires Windows and Microsoft cl.exe targeting x86.
#endif

static_assert(sizeof(void*) == 4, "SAVi requires 32-bit pointers.");
static_assert(_MSVC_LANG >= 202002L, "SAVi requires C++20 or later.");

namespace {

HINSTANCE plugin_module = nullptr;
}

// Deferred ASI entry point

extern "C" void __cdecl InitializeASI() noexcept {
    SAVi::initialize(plugin_module);
}

// Retain the module handle under loader lock; initialization stays deferred

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        plugin_module = module;
    }

    return TRUE;
}
