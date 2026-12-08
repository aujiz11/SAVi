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

#include "client/session.hpp"
#include "client/drawing.hpp"
#include "logger.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>

namespace SAMP {
class CFonts;
}
struct ID3DXSprite;

namespace SAVi::Client {

struct ModuleReference {
    ModuleReference() noexcept = default;
    ModuleReference(const ModuleReference&) = delete;
    ModuleReference& operator=(const ModuleReference&) = delete;

    HMODULE module = nullptr;

    ~ModuleReference() noexcept {
        if (module) {
            FreeLibrary(module);
        }
    }
};

using SpriteGetDevice = HRESULT(WINAPI*)(void*, IDirect3DDevice9**);

extern Session* active_session;
extern HMODULE pinned_audio_module;
extern HMODULE pinned_extension_module;

template <class T>
bool read_native_field(const void* owner, UPtr offset, T& result) noexcept {
    if (!owner) {
        return false;
    }

    const auto owner_address = reinterpret_cast<UPtr>(owner);

    if (offset > std::numeric_limits<UPtr>::max() - owner_address) {
        return false;
    }

    SIZE_T read = 0;
    const BOOL read_succeeded = ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(owner_address + offset), &result, sizeof(result), &read);
    const DWORD error_code = read_succeeded ? ERROR_SUCCESS : GetLastError();
    static Logger::OnceNotice read_failure;

    if (!read_succeeded) {
        read_failure.write_code(Logger::Level::warning, "Client", "ReadProcessMemory, native field unavailable", error_code);
        return false;
    }

    if (read != sizeof(result)) {
        read_failure.write(Logger::Level::warning, "Client", "Native field read was incomplete, access rejected.");
        return false;
    }

    return true;
}

template <Size N>
bool copy_native_string(const char* source, std::array<char, N>& copy, std::string_view& result) noexcept {
    if (!source) {
        return false;
    }

    Size copied_byte_count = 0;

    while (copied_byte_count < copy.size()) {
        const auto address = reinterpret_cast<UPtr>(source) + copied_byte_count;
        const auto read_byte_count = std::min(copy.size() - copied_byte_count, 4096u - (address & 4095u));
        SIZE_T bytes_read = 0;

        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), copy.data() + copied_byte_count, read_byte_count, &bytes_read) ||
            bytes_read != read_byte_count) {
            return false;
        }

        if (const auto* terminator = static_cast<const char*>(std::memchr(copy.data() + copied_byte_count, 0, read_byte_count))) {
            result = {copy.data(), static_cast<Size>(terminator - copy.data())};
            return true;
        }

        copied_byte_count += read_byte_count;
    }

    return false;
}

template <class T>
bool write_native_field(void* owner, UPtr offset, const T& value) noexcept {
    if (!owner) {
        return false;
    }

    SIZE_T written = 0;
    return WriteProcessMemory(GetCurrentProcess(), static_cast<U8*>(owner) + offset, &value, sizeof(value), &written) && written == sizeof(value);
}
template <Size N>
bool matches_live_bytes(HMODULE module, UPtr rva, const ByteArray<N>& bytes, const char* module_name = "samp.dll") noexcept {
    ByteArray<N> actual{};
    const bool site_is_verified = read_native_field(module, rva, actual) && actual == bytes;

    if (!site_is_verified) {
        std::array<char, 192> diagnostic{};
        std::snprintf(
            diagnostic.data(),
            diagnostic.size(),
            "Live bytes unreadable or changed at %s+0x%08lx, site rejected.",
            module_name,
            static_cast<unsigned long>(rva));
        Logger::write(Logger::Level::warning, "Client", diagnostic.data());
    }

    return site_is_verified;
}

template <class Function>
Function vtable_method(void* object, Size slot) noexcept {
    return reinterpret_cast<Function>((*static_cast<void***>(object))[slot]);
}
using NativeLabelDraw = void(__thiscall*)(SAMP::CFonts*, ID3DXSprite*, const char*, RECT, int, DWORD, BOOL);

struct HookBinding {
    UPtr rva;
    void* replacement;
    void** original;
    void* target = nullptr;
};
struct HookSet {
    std::array<HookBinding, 32> entries{};
    Size count = 0;
    bool create(Session& session, HookBinding hook);
    void rollback(Session& session, Size start) noexcept;
};

bool file_hash_matches(HMODULE module, const char* expected_hex_digest) noexcept;
bool dialog_sites_match(HMODULE module) noexcept;
bool draw_owned_dialog_text(void* fonts, void* sprite, const char* text, RECT rect, int flags, DWORD color, BOOL shadow) noexcept;
bool register_device_hooks(Session& session, HookSet& hooks);
void register_label_hooks(Session& session, HookSet& hooks);
void register_extension_label_hooks(Session& session, HookSet& hooks);
void register_chat_hooks(Session& session, HookSet& hooks);
void register_window_hooks(Session& session, HookSet& hooks);
void register_input_hooks(Session& session, HookSet& hooks);
void register_dialog_hooks(Session& session, HookSet& hooks);
void register_extension_dialog_hooks(Session& session, HookSet& hooks);

} // namespace SAVi::Client
