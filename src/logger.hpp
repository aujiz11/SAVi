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

#include <atomic>

namespace SAVi::Logger {

enum class Level {
    info,
    warning,
    error
};

// One-time diagnostics

class OnceNotice {
    public:
    void write(Level level, const char* component, const char* message) noexcept;
    void write_code(Level level, const char* component, const char* message, U32 code) noexcept;

    private:
    std::atomic_flag reported_ = ATOMIC_FLAG_INIT;
};

// Session initialization and log records

bool initialize() noexcept;
void write(Level level, const char* component, const char* message) noexcept;
void write_code(Level level, const char* component, const char* message, U32 code) noexcept;

} // namespace SAVi::Logger
