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
#include <windows.h>
#include <imm.h>
#include <string>
#include <string_view>

namespace SAVi::Unicode {

bool copy_clipboard_text(const wchar_t* value, SIZE_T capacity_bytes, Size unit_limit, std::wstring& text);
bool read_clipboard_text(HWND window, Size unit_limit, std::wstring& text);
bool write_clipboard_text(HWND window, std::wstring_view text);
bool read_ime_string(HIMC context, DWORD kind, std::wstring& text);

} // namespace SAVi::Unicode
