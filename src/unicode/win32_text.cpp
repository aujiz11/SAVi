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

#include "unicode/win32_text.hpp"

#include "common/scope_exit.hpp"
#include "unicode/text.hpp"
#include "logger.hpp"
#include <algorithm>
#include <cstring>
#include <cwchar>

namespace SAVi::Unicode {

bool copy_clipboard_text(const wchar_t* value, SIZE_T capacity_bytes, Size unit_limit, std::wstring& text) {
    if (!value || capacity_bytes < sizeof(wchar_t)) {
        return false;
    }

    const auto* end = std::wmemchr(value, 0, std::min<Size>(capacity_bytes / sizeof(wchar_t), unit_limit + 1));

    if (!end) {
        return false;
    }

    text.assign(value, end);
    return true;
}

bool read_clipboard_text(HWND window, Size unit_limit, std::wstring& text) {
    bool opened = false;
    DWORD error = ERROR_SUCCESS;

    for (unsigned attempt = 0; attempt < 10; ++attempt) {
        if (OpenClipboard(window)) {
            opened = true;
            break;
        }

        error = GetLastError();

        if (attempt != 9) {
            Sleep(1);
        }
    }

    if (!opened) {
        static Logger::OnceNotice clipboard_busy;
        clipboard_busy.write_code(Logger::Level::warning, "Input", "OpenClipboard unavailable after bounded retries", error);
        return false;
    }

    const Common::ScopeExit close_clipboard([]() noexcept {
        CloseClipboard();
    });

    const HANDLE handle = GetClipboardData(CF_UNICODETEXT);
    const SIZE_T size = handle ? GlobalSize(handle) : 0;

    if (size < sizeof(wchar_t)) {
        return false;
    }

    const auto* value = static_cast<const wchar_t*>(GlobalLock(handle));

    if (!value) {
        return false;
    }

    const Common::ScopeExit unlock_text([handle]() noexcept {
        GlobalUnlock(handle);
    });

    return copy_clipboard_text(value, size, unit_limit, text);
}

bool write_clipboard_text(HWND window, std::wstring_view text) {
    const auto length = text.size();

    if (!length || !OpenClipboard(window)) {
        return false;
    }

    const Common::ScopeExit close_clipboard([]() noexcept {
        CloseClipboard();
    });

    const auto bytes = (length + 1) * sizeof(wchar_t);
    const HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);

    if (!memory) {
        return false;
    }

    Common::ScopeExit free_memory([memory]() noexcept {
        GlobalFree(memory);
    });

    {
        auto* target = static_cast<wchar_t*>(GlobalLock(memory));

        if (!target) {
            return false;
        }

        const Common::ScopeExit unlock_text([memory]() noexcept {
            GlobalUnlock(memory);
        });

        std::wmemcpy(target, text.data(), length);
        target[length] = 0;
    }

    if (!EmptyClipboard() || !SetClipboardData(CF_UNICODETEXT, memory)) {
        return false;
    }

    free_memory.release();
    return true;
}

bool read_ime_string(HIMC context, DWORD kind, std::wstring& text) {
    const LONG bytes = ImmGetCompositionStringW(context, kind, nullptr, 0);

    if (bytes < 0 || bytes % sizeof(wchar_t) || bytes > static_cast<LONG>(Unicode::max_input_bytes)) {
        return false;
    }

    text.resize(static_cast<Size>(bytes) / sizeof(wchar_t));

    if (!bytes) {
        return true;
    }

    return ImmGetCompositionStringW(context, kind, text.data(), static_cast<DWORD>(bytes)) == bytes;
}

} // namespace SAVi::Unicode
