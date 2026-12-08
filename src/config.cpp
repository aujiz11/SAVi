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

#include "config.hpp"

#include "logger.hpp"

#include <array>
#include <cstdio>
#include <cwchar>

namespace SAVi::Config {

// Settings path

bool resolve_settings_path(HINSTANCE module, std::array<wchar_t, MAX_PATH>& settings_path) noexcept {
    const DWORD path_length = GetModuleFileNameW(module, settings_path.data(), static_cast<DWORD>(settings_path.size()));

    if (path_length == 0) {
        const DWORD error_code = GetLastError();
        SAVi::Logger::write_code(SAVi::Logger::Level::error, "Config", "GetModuleFileNameW, settings path unavailable", error_code);
        return false;
    }

    if (path_length < 4 || path_length >= settings_path.size() || settings_path[path_length - 4] != L'.') {
        SAVi::Logger::write(SAVi::Logger::Level::error, "Config", "ASI path is truncated or has no replaceable extension, Unicode disabled.");
        return false;
    }

    std::wmemcpy(settings_path.data() + path_length - 3, L"ini", 3);
    return true;
}

// Option loading

Options read_options(HINSTANCE module) {
    Options options;
    std::array<wchar_t, MAX_PATH> settings_path{};

    if (!resolve_settings_path(module, settings_path)) {
        options.enabled = false;
        return options;
    }

    options.enabled = GetPrivateProfileIntW(L"Unicode", L"Enabled", 1, settings_path.data()) != 0;
    options.labels = GetPrivateProfileIntW(L"Unicode", L"Labels", 1, settings_path.data()) != 0;
    options.chat = GetPrivateProfileIntW(L"Unicode", L"Chat", 1, settings_path.data()) != 0;
    options.input = GetPrivateProfileIntW(L"Unicode", L"Input", 1, settings_path.data()) != 0;
    options.dialog = GetPrivateProfileIntW(L"Unicode", L"Dialog", 1, settings_path.data()) != 0;

    std::array<wchar_t, 64> locale_name{};
    GetPrivateProfileStringW(L"Unicode", L"Locale", L"en-us", locale_name.data(), static_cast<DWORD>(locale_name.size()), settings_path.data());

    if (!IsValidLocaleName(locale_name.data())) {
        options.enabled = false;
        SAVi::Logger::write(SAVi::Logger::Level::error, "Config", "Invalid Locale configuration, Unicode disabled.");
        return options;
    }

    options.locale = locale_name.data();
    return options;
}

// Configuration diagnostics

void log_configuration(const Options& options) noexcept {
    std::array<char, 512> diagnostic{};
    std::snprintf(
        diagnostic.data(),
        diagnostic.size(),
        "Unicode enabled=%u, chat=%u, labels=%u, input=%u, dialog=%u, encoding=UTF-8.",
        static_cast<unsigned>(options.enabled),
        static_cast<unsigned>(options.chat),
        static_cast<unsigned>(options.labels),
        static_cast<unsigned>(options.input),
        static_cast<unsigned>(options.dialog));
    SAVi::Logger::write(SAVi::Logger::Level::info, "Config", diagnostic.data());
}

} // namespace SAVi::Config
