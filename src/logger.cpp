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

#include "logger.hpp"

#include "common/types.hpp"
#include "version.hpp"

#include <windows.h>

#include <array>
#include <cstdio>
#include <string>

namespace SAVi::Logger {
namespace {

// Preserve the caller's Win32 error state

struct LastErrorScope {
    LastErrorScope() noexcept = default;
    LastErrorScope(const LastErrorScope&) = delete;
    LastErrorScope& operator=(const LastErrorScope&) = delete;

    DWORD caller_error = GetLastError();

    ~LastErrorScope() noexcept {
        SetLastError(caller_error);
    }
};

// Process-lifetime session state

SRWLOCK session_lock = SRWLOCK_INIT;
HANDLE session_file = INVALID_HANDLE_VALUE;
bool session_open_attempted = false;

// Scoped ownership of the session lock

struct SessionLock {
    SessionLock() noexcept {
        AcquireSRWLockExclusive(&session_lock);
    }

    ~SessionLock() noexcept {
        ReleaseSRWLockExclusive(&session_lock);
    }

    SessionLock(const SessionLock&) = delete;
    SessionLock& operator=(const SessionLock&) = delete;
};

// Session file preparation

DWORD open_session_file() {
    HMODULE module = nullptr;

    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<const wchar_t*>(&session_file), &module)) {
        return GetLastError();
    }

    std::wstring log_path(32768, L'\0');
    const DWORD path_length = GetModuleFileNameW(module, log_path.data(), static_cast<DWORD>(log_path.size()));

    if (path_length == 0) {
        return GetLastError();
    }

    if (path_length >= log_path.size()) {
        return ERROR_INSUFFICIENT_BUFFER;
    }

    log_path.resize(path_length);
    const auto separator = log_path.find_last_of(L"\\/");

    if (separator == std::wstring::npos) {
        return ERROR_BAD_PATHNAME;
    }

    log_path.resize(separator + 1);
    log_path += L"SAVi.log";

    session_file = CreateFileW(log_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    return session_file == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
}

// UTF-8 record formatting.

const char* level_name(Level level) noexcept {
    switch (level) {
    case Level::error:
        return "ERROR";
    case Level::warning:
        return "WARN";
    case Level::info:
    default:
        return "INFO";
    }
}

std::string format_log_record(Level level, const char* component, const char* message) {
    SYSTEMTIME local_time{};
    GetLocalTime(&local_time);
    std::array<char, 160> prefix{};
    std::snprintf(
        prefix.data(),
        prefix.size(),
        "[%04u-%02u-%02u %02u:%02u:%02u.%03u] [%-5s] [%s] ",
        local_time.wYear,
        local_time.wMonth,
        local_time.wDay,
        local_time.wHour,
        local_time.wMinute,
        local_time.wSecond,
        local_time.wMilliseconds,
        level_name(level),
        component ? component : "SAVi");

    std::string record = prefix.data();
    const std::string message_text = message ? message : "";
    const auto last_content_index = message_text.find_last_not_of("\r\n");

    if (last_content_index != std::string::npos) {
        for (Size index = 0; index <= last_content_index; ++index) {
            const char character = message_text[index];
            record += character == '\r' || character == '\n' ? ' ' : character;
        }
    }

    record += "\r\n";
    return record;
}

} // namespace

// Session initialization and record writes

bool initialize() noexcept {
    LastErrorScope caller_error;
    DWORD error = ERROR_SUCCESS;
    {
        SessionLock lock;

        if (session_open_attempted) {
            return session_file != INVALID_HANDLE_VALUE;
        }

        session_open_attempted = true;

        try {
            error = open_session_file();
        } catch (...) {
            error = ERROR_NOT_ENOUGH_MEMORY;
        }
    }

    if (error != ERROR_SUCCESS) {
        std::array<char, 160> message{};
        std::snprintf(message.data(), message.size(), "Cannot create session log (code=0x%08lx), debugger output remains available.", error);
        write(Level::error, "Logger", message.data());
        return false;
    }

    std::array<char, 96> message{};
    std::snprintf(message.data(), message.size(), "Session started - SAVi %s.", SAVi::version);
    write(Level::info, "Logger", message.data());
    return true;
}

void write(Level level, const char* component, const char* message) noexcept {
    LastErrorScope caller_error;

    try {
        SessionLock lock;
        const auto record = format_log_record(level, component, message);
        OutputDebugStringA(record.c_str());

        if (session_file == INVALID_HANDLE_VALUE) {
            return;
        }

        DWORD bytes_written = 0;
        bool record_written = false;

        if (record.size() <= MAXDWORD) {
            record_written = WriteFile(session_file, record.data(), static_cast<DWORD>(record.size()), &bytes_written, nullptr) != FALSE;
        }

        if (record_written && bytes_written == record.size()) {
            return;
        }

        CloseHandle(session_file);
        session_file = INVALID_HANDLE_VALUE;
        OutputDebugStringA("[SAVi] Session log write failed, debugger output remains available.\n");
    } catch (...) {
        OutputDebugStringA("[SAVi] Logger unavailable, diagnostic dropped.\n");
    }
}

void write_code(Level level, const char* component, const char* message, U32 code) noexcept {
    LastErrorScope caller_error;
    std::array<char, 768> diagnostic{};
    std::snprintf(diagnostic.data(), diagnostic.size(), "%s (code=0x%08lx).", message ? message : "Operation failed", static_cast<unsigned long>(code));
    write(level, component, diagnostic.data());
}

// One-time diagnostics

void OnceNotice::write(Level level, const char* component, const char* message) noexcept {
    if (!reported_.test(std::memory_order_relaxed) && !reported_.test_and_set(std::memory_order_relaxed)) {
        Logger::write(level, component, message);
    }
}

void OnceNotice::write_code(Level level, const char* component, const char* message, U32 code) noexcept {
    if (!reported_.test(std::memory_order_relaxed) && !reported_.test_and_set(std::memory_order_relaxed)) {
        Logger::write_code(level, component, message, code);
    }
}

} // namespace SAVi::Logger
