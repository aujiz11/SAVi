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

#include "client.hpp"

#include "common/types.hpp"
#include "common/scope_exit.hpp"
#include "unicode_chat.hpp"
#include "unicode_input.hpp"
#include "unicode_labels.hpp"
#include "unicode_dialog.hpp"
#include "logger.hpp"

#include "samp/CDialog.h"
#include "samp/sampapi.h"
#include "samp/CChat.h"
#include "samp/CInput.h"
#include "samp/CNetGame.h"
#include "samp/CPlayerPool.h"
#include "samp/CLocalPlayer.h"
#include "samp/CFonts.h"

#include <MinHook.h>
#include <bcrypt.h>
#include <intrin.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <limits>
#include <type_traits>

namespace SAVi::Client {
namespace {
// Native layouts and callback interfaces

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

struct NativeSite {
    UPtr rva;
    ByteArray<8> bytes;
};

struct FontDesc {
    INT height;
    UINT width;
    UINT weight;
    UINT mip_levels;
    BOOL italic;
    BYTE charset;
    BYTE output_precision;
    BYTE quality;
    BYTE pitch_and_family;
    wchar_t face[32];
};
static_assert(sizeof(FontDesc) == 88);

struct Vector3 {
    float x;
    float y;
    float z;
};

using FontGetDescription = HRESULT(WINAPI*)(void*, FontDesc*);
using FontGetMetrics = BOOL(WINAPI*)(void*, TEXTMETRICW*);
using SpriteGetDevice = HRESULT(WINAPI*)(void*, IDirect3DDevice9**);
using SpriteGetTransform = HRESULT(WINAPI*)(void*, D3DMATRIX*);
using SpriteDraw = HRESULT(WINAPI*)(void*, IDirect3DTexture9*, const RECT*, const Vector3*, const Vector3*, D3DCOLOR);

// DL-R1 image profile

inline constexpr DWORD dl_timestamp = 0x5a6a3130;
inline constexpr DWORD dl_image_size = 0x2be000;
inline constexpr DWORD dl_entry_rva = 0xfdb60;
inline constexpr UPtr gta_screen_width_rva = 0x817044;

// Font and device sites

inline constexpr UPtr font_description_rva = 0x737c0;
inline constexpr UPtr font_metrics_rva = 0x737e0;
inline constexpr UPtr little_draw_rva = 0x6af20;
inline constexpr UPtr fonts_lost_rva = 0x6abc0;
inline constexpr UPtr fonts_reset_rva = 0x6ac00;

inline constexpr ByteArray<16> fonts_lost_bytes = {0x56, 0x8b, 0xf1, 0x8b, 0x06, 0x8b, 0x08, 0x50, 0xff, 0x51, 0x40, 0x8b, 0x46, 0x04, 0x8b, 0x10};
inline constexpr ByteArray<16> fonts_reset_bytes = {0x56, 0x8b, 0xf1, 0x8b, 0x06, 0x8b, 0x08, 0x50, 0xff, 0x51, 0x44, 0x8b, 0x46, 0x04, 0x8b, 0x10};
inline constexpr ByteArray<16> font_description_bytes = {0x8b, 0x44, 0x24, 0x04, 0x8b, 0x40, 0x04, 0x8b, 0x08, 0x89, 0x44, 0x24, 0x04, 0xff, 0x61, 0x14};
inline constexpr ByteArray<16> font_metrics_bytes = {0x8b, 0x44, 0x24, 0x04, 0x8b, 0x40, 0x04, 0x8b, 0x08, 0x89, 0x44, 0x24, 0x04, 0xff, 0x61, 0x1c};
inline constexpr ByteArray<16> little_draw_bytes = {0x51, 0x56, 0x57, 0x8b, 0x7c, 0x24, 0x14, 0x85, 0xff, 0x8b, 0xf1, 0x0f, 0x84, 0x56, 0x01, 0x00};

// Chat sites and field offsets

inline constexpr UPtr chat_render_rva = 0x673b0;
inline constexpr UPtr chat_add_rva = 0x67650;
inline constexpr UPtr chat_entry_rva = 0x66ee0;
inline constexpr UPtr chat_direct_call_rva = 0x67927;
inline constexpr UPtr chat_cached_call_rva = 0x67a3d;
inline constexpr UPtr chat_direct_return_rva = 0x6792c;
inline constexpr UPtr chat_cached_return_rva = 0x67a42;
inline constexpr UPtr scrollbar_position_offset = 0x8e;
inline constexpr UPtr chat_message_rva = 0x67be0;
inline constexpr UPtr chat_prepare_rva = 0xb5c40;

inline constexpr ByteArray<14> chat_render_bytes = {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x83, 0xec, 0x70, 0x53, 0x55, 0x56, 0x8b, 0xf1};
inline constexpr ByteArray<16> chat_add_bytes = {0x55, 0x56, 0x8b, 0xe9, 0x57, 0x8d, 0xbd, 0x32, 0x01, 0x00, 0x00, 0x8d, 0xb5, 0x2e, 0x02, 0x00};
inline constexpr ByteArray<15> chat_entry_bytes = {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x81, 0xec, 0x0c, 0x02, 0x00, 0x00, 0x53, 0x8b, 0xd9};
inline constexpr ByteArray<5> chat_direct_call_bytes = {0xe8, 0x84, 0xfa, 0xff, 0xff};
inline constexpr ByteArray<5> chat_cached_call_bytes = {0xe8, 0x6e, 0xf9, 0xff, 0xff};

// Label sites

inline constexpr UPtr label_draw_rva = 0x6b6d0;
inline constexpr UPtr label_begin_rva = 0x6b6b0;
inline constexpr UPtr label_end_rva = 0x6b6c0;
inline constexpr UPtr label_font_call_rva = 0x6b821;
inline constexpr UPtr label_font_return_rva = 0x6b826;

inline constexpr ByteArray<11> label_draw_bytes = {0x83, 0xec, 0x64, 0x53, 0x56, 0x57, 0x8b, 0xf9, 0x83, 0x3f, 0x00};
inline constexpr ByteArray<16> label_begin_bytes = {0x8b, 0x41, 0x04, 0x85, 0xc0, 0x74, 0x08, 0x8b, 0x08, 0x6a, 0x10, 0x50, 0xff, 0x51, 0x20, 0xc3};
inline constexpr ByteArray<14> label_end_bytes = {0x8b, 0x41, 0x04, 0x85, 0xc0, 0x74, 0x06, 0x8b, 0x08, 0x50, 0xff, 0x51, 0x2c, 0xc3};
inline constexpr ByteArray<5> label_font_call_bytes = {0xe8, 0xfa, 0xf6, 0xff, 0xff};

// Window and input sites

inline constexpr UPtr input_open_rva = 0x68ec0;
inline constexpr UPtr input_close_rva = 0x68fc0;
inline constexpr UPtr input_process_rva = 0x69410;
inline constexpr UPtr input_recall_up_rva = 0x69070;
inline constexpr UPtr input_recall_down_rva = 0x690e0;
inline constexpr UPtr input_refresh_rva = 0x61940;
inline constexpr UPtr edit_message_rva = 0x88da0;
inline constexpr UPtr edit_render_rva = 0x8ee80;
inline constexpr UPtr edit_set_wide_rva = 0x9b9a0;
inline constexpr UPtr default_command_rva = 0x67f50;
inline constexpr UPtr native_window_proc_rva = 0x610d0;
inline constexpr UPtr audio_window_proc_rva = 0x69f00;
inline constexpr UPtr audio_previous_proc_rva = 0x65ca20;
inline constexpr UPtr edit_buffer_offset = 0x4d;
inline constexpr UPtr edit_caret_offset = 0x119;
inline constexpr UPtr edit_anchor_offset = 0x11e;

inline constexpr std::array input_sites = {
    NativeSite{native_window_proc_rva + 5, {0x83, 0xec, 0x10, 0x83, 0xf8, 0x0a, 0x76, 0x08}},
    NativeSite{input_open_rva, {0x83, 0xec, 0x10, 0x56, 0x8b, 0xf1, 0x8b, 0x86}},
    NativeSite{input_close_rva, {0x56, 0x8b, 0xf1, 0x8b, 0x86, 0xe0, 0x14, 0x00}},
    NativeSite{input_process_rva, {0x81, 0xec, 0x88, 0x00, 0x00, 0x00, 0x56, 0x8b}},
    NativeSite{input_recall_up_rva, {0x56, 0x8b, 0xf1, 0x8b, 0x8e, 0xf4, 0x1a, 0x00}},
    NativeSite{input_recall_down_rva, {0x56, 0x8b, 0xf1, 0x8b, 0x86, 0xf0, 0x1a, 0x00}},
    NativeSite{input_refresh_rva, {0x56, 0x8b, 0x35, 0x1c, 0x7c, 0xc9, 0x00, 0x85}},
    NativeSite{edit_message_rva, {0x56, 0x8b, 0xf1, 0x8a, 0x46, 0x3c, 0x84, 0xc0}},
    NativeSite{edit_render_rva, {0x83, 0xec, 0x2c, 0x56, 0x8b, 0xf1, 0x8a, 0x46}},
    NativeSite{edit_set_wide_rva, {0x53, 0x8b, 0x5c, 0x24, 0x08, 0x56, 0x57, 0x53}},
    NativeSite{0x69340, {0x64, 0xa1, 0x00, 0x00, 0x00, 0x00, 0x6a, 0xff}},
    NativeSite{0x69150, {0x53, 0x55, 0x56, 0x57, 0x8b, 0xf9, 0x8b, 0x87}},
    NativeSite{0x5860, {0x64, 0xa1, 0x00, 0x00, 0x00, 0x00, 0x6a, 0xff}},
};

// Shared client state

Session* active_session = nullptr;

// Native memory and dispatch access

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

bool common_sites_match(HMODULE module) noexcept;
bool label_sites_match(HMODULE module) noexcept;
bool chat_sites_match(HMODULE module) noexcept;
bool is_compatible_dl_client(HMODULE module) noexcept;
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

bool read_font_metrics(const Session& session, void* font, FontDesc& description, TEXTMETRICW& metrics) noexcept;

} // namespace

// Shared hook records and little-font callback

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
static bool register_native_hooks(Session& session, HookSet& hooks);
static bool activate_native_hooks(Session& session, HMODULE module, const HookSet& hooks);
static bool register_device_hooks(Session& session, HookSet& hooks);
static void register_chat_hooks(Session& session, HookSet& hooks);
static void register_input_hooks(Session& session, HookSet& hooks);
static void register_label_hooks(Session& session, HookSet& hooks);
static bool hook_call_succeeded(int status, const char* operation, UPtr rva) noexcept;

// Client observation and identity
namespace {
bool read_image_headers(HMODULE module, IMAGE_NT_HEADERS32& nt) noexcept {
    IMAGE_DOS_HEADER dos{};

    if (!read_native_field(module, 0, dos)) {
        return false;
    }

    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < static_cast<LONG>(sizeof(dos)) || dos.e_lfanew > 0x100000) {
        return false;
    }

    if (!read_native_field(module, static_cast<UPtr>(dos.e_lfanew), nt)) {
        return false;
    }

    if (nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt.FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER32) || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        return false;
    }

    return true;
}

Observation observe_client_image(HMODULE module) noexcept {
    Observation result{ObservationState::unknown};
    IMAGE_NT_HEADERS32 nt{};

    if (!read_image_headers(module, nt)) {
        return result;
    }

    result.timestamp = nt.FileHeader.TimeDateStamp;
    result.image_size = nt.OptionalHeader.SizeOfImage;

    if (result.timestamp != dl_timestamp || result.image_size != dl_image_size || nt.OptionalHeader.AddressOfEntryPoint != dl_entry_rva) {
        return result;
    }

    ByteArray<chat_render_bytes.size()> chat{};
    ByteArray<label_draw_bytes.size()> label{};
    result.chat_bytes_match = read_native_field(module, chat_render_rva, chat) && chat == chat_render_bytes;
    result.label_bytes_match = read_native_field(module, label_draw_rva, label) && label == label_draw_bytes;
    result.state = ObservationState::dl_candidate;
    return result;
}

} // namespace

Observation observe_loaded_client() noexcept {
    ModuleReference reference;

    if (!GetModuleHandleExW(0, L"samp.dll", &reference.module)) {
        return {};
    }

    return observe_client_image(reference.module);
}

namespace {
bool file_hash_matches(HMODULE module, const char* expected_hex_digest) noexcept {
    std::array<wchar_t, 32768> path{};
    const DWORD path_length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));

    if (!path_length || path_length >= path.size()) {
        return false;
    }

    const HANDLE file = CreateFileW(path.data(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);

    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    const Common::ScopeExit close_file([file]() noexcept {
        CloseHandle(file);
    });

    std::array<UCHAR, 32> digest{};
    DWORD object_size = 0, property_bytes_read = 0;
    BCRYPT_ALG_HANDLE algorithm = nullptr;

    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
        return false;
    }

    const Common::ScopeExit close_algorithm([algorithm]() noexcept {
        BCryptCloseAlgorithmProvider(algorithm, 0);
    });

    if (BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&object_size), sizeof(object_size), &property_bytes_read, 0) < 0) {
        return false;
    }

    std::array<UCHAR, 1024> hash_object{};

    if (object_size > hash_object.size()) {
        return false;
    }

    BCRYPT_HASH_HANDLE hash = nullptr;

    if (BCryptCreateHash(algorithm, &hash, hash_object.data(), object_size, nullptr, 0, 0) < 0) {
        return false;
    }

    const Common::ScopeExit destroy_hash([hash]() noexcept {
        BCryptDestroyHash(hash);
    });

    std::array<UCHAR, 32768> buffer{};

    for (;;) {
        DWORD bytes_read = 0;

        if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &bytes_read, nullptr)) {
            return false;
        }

        if (!bytes_read) {
            break;
        }

        if (BCryptHashData(hash, buffer.data(), bytes_read, 0) < 0) {
            return false;
        }
    }

    if (BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0) {
        return false;
    }

    constexpr char hex[] = "0123456789abcdef";
    std::array<char, 65> actual_hex_digest{};

    for (Size byte_index = 0; byte_index < digest.size(); ++byte_index) {
        actual_hex_digest[byte_index * 2] = hex[digest[byte_index] >> 4];
        actual_hex_digest[byte_index * 2 + 1] = hex[digest[byte_index] & 15];
    }

    return std::strcmp(actual_hex_digest.data(), expected_hex_digest) == 0;
}

bool common_sites_match(HMODULE module) noexcept {
    if (!matches_live_bytes(module, fonts_lost_rva, fonts_lost_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, fonts_reset_rva, fonts_reset_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, font_description_rva, font_description_bytes)) {
        return false;
    }

    return matches_live_bytes(module, font_metrics_rva, font_metrics_bytes);
}

bool label_sites_match(HMODULE module) noexcept {
    if (!matches_live_bytes(module, label_draw_rva, label_draw_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, little_draw_rva, little_draw_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, label_begin_rva, label_begin_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, label_end_rva, label_end_bytes)) {
        return false;
    }

    return matches_live_bytes(module, label_font_call_rva, label_font_call_bytes);
}

bool chat_sites_match(HMODULE module) noexcept {
    if (!matches_live_bytes(module, chat_render_rva, chat_render_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, chat_add_rva, chat_add_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, chat_entry_rva, chat_entry_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, chat_direct_call_rva, chat_direct_call_bytes)) {
        return false;
    }

    return matches_live_bytes(module, chat_cached_call_rva, chat_cached_call_bytes);
}

bool game_layout_matches(UPtr loaded_base, const IMAGE_NT_HEADERS32& nt) noexcept {
    // Native operands and the GTA message-loop sites require this fixed layout
    constexpr UPtr game_image_base = 0x400000;
    return loaded_base == game_image_base && nt.OptionalHeader.ImageBase == game_image_base &&
        nt.OptionalHeader.SizeOfImage >= gta_screen_width_rva + sizeof(int);
}

bool is_compatible_game(HMODULE module) noexcept {
    IMAGE_NT_HEADERS32 nt{};

    if (!read_image_headers(module, nt)) {
        Logger::write(Logger::Level::warning, "Client", "GTA image is not a readable x86 PE, hooks disabled.");
        return false;
    }

    if (!game_layout_matches(reinterpret_cast<UPtr>(module), nt)) {
        Logger::write(Logger::Level::warning, "Client", "GTA image base or required address range is incompatible, hooks disabled.");
        return false;
    }

    int screen_width_px = 0;

    if (!read_native_field(module, gta_screen_width_rva, screen_width_px)) {
        Logger::write(Logger::Level::warning, "Client", "GTA screen-width address is unavailable, hooks disabled.");
        return false;
    }

    return true;
}

bool is_compatible_dl_client(HMODULE module) noexcept {
    if (observe_client_image(module).state != ObservationState::dl_candidate) {
        Logger::write(Logger::Level::warning, "Client", "Loaded SA-MP image is not the supported DL-R1 candidate.");
        return false;
    }

    if (GetModuleHandleW(L"omp-client.dll")) {
        Logger::write(Logger::Level::warning, "Client", "omp-client.dll is loaded, this configuration remains native.");
        return false;
    }

    return common_sites_match(module);
}

} // namespace

// Native font and sprite access
namespace {
bool read_font_metrics(const Session& client_runtime, void* font, FontDesc& font_description, TEXTMETRICW& font_metrics) noexcept {
    static Logger::OnceNotice font_notice;

    if (!font) {
        font_notice.write(Logger::Level::warning, "Client", "Native font object is missing, font access rejected.");
        return false;
    }

    if (reinterpret_cast<UPtr>(vtable_method<FontGetDescription>(font, 5)) != client_runtime.module_base + font_description_rva ||
        reinterpret_cast<UPtr>(vtable_method<FontGetMetrics>(font, 7)) != client_runtime.module_base + font_metrics_rva) {
        font_notice.write(Logger::Level::warning, "Client", "Native font dispatch differs from verified DL-R1 wrappers, font access rejected.");
        return false;
    }

    const HRESULT description_result = vtable_method<FontGetDescription>(font, 5)(font, &font_description);

    if (FAILED(description_result)) {
        font_notice.write_code(Logger::Level::warning, "Client", "Native font GetDescription", static_cast<U32>(description_result));
        return false;
    }

    if (!vtable_method<FontGetMetrics>(font, 7)(font, &font_metrics)) {
        font_notice.write(Logger::Level::warning, "Client", "Native font GetTextMetrics failed, font access rejected.");
        return false;
    }

    if (!std::wmemchr(font_description.face, 0, std::size(font_description.face))) {
        font_notice.write(Logger::Level::warning, "Client", "Native font face is unterminated, font access rejected.");
        return false;
    }

    return true;
}

} // namespace

bool read_screen_sprite_device(void* sprite, Microsoft::WRL::ComPtr<IDirect3DDevice9>& device) noexcept {
    static Logger::OnceNotice sprite_notice;
    D3DMATRIX transform{};
    const HRESULT device_result = vtable_method<SpriteGetDevice>(sprite, 3)(sprite, device.GetAddressOf());

    if (FAILED(device_result)) {
        sprite_notice.write_code(Logger::Level::warning, "Client", "Native sprite GetDevice", static_cast<U32>(device_result));
        return false;
    }

    const HRESULT transform_result = vtable_method<SpriteGetTransform>(sprite, 4)(sprite, &transform);

    if (FAILED(transform_result)) {
        sprite_notice.write_code(Logger::Level::warning, "Client", "Native sprite GetTransform", static_cast<U32>(transform_result));
        return false;
    }

    for (unsigned row_index = 0; row_index < 4; ++row_index) {
        for (unsigned column_index = 0; column_index < 4; ++column_index) {
            if (transform.m[row_index][column_index] != (row_index == column_index ? 1.0f : 0.0f)) {
                sprite_notice.write(
                    Logger::Level::warning,
                    "Client",
                    "Native sprite transform is outside the verified screen-space "
                    "contract, native draw retained.");
                return false;
            }
        }
    }

    return true;
}

HRESULT draw_sprite(void* sprite, IDirect3DTexture9* texture, float x, float y) {
    const Vector3 position{x, y, 0};
    return vtable_method<SpriteDraw>(sprite, 9)(sprite, texture, nullptr, nullptr, &position, 0xffffffff);
}

HRESULT flush_sprite(void* sprite) {
    using Flush = HRESULT(WINAPI*)(void*);
    return vtable_method<Flush>(sprite, 10)(sprite);
}

// Window ownership and native message routing

struct InputChainProbe {
    HWND window;
    unsigned visits = 0;
};

inline constexpr char verified_extension_hash[] = "be83a78ee0ccacd6cda1568970aec4b56660cbd40536cc76731def522b4e7c4d";
inline constexpr UPtr extension_window_proc_rva = 0x3d660;
inline constexpr UPtr extension_previous_proc_rva = 0xc6ffc;
static constexpr WPARAM input_probe_marker = 0x53415649;

using NativePeekMessage = BOOL(WINAPI*)(LPMSG, HWND, UINT, UINT, UINT);
using NativeDispatchMessage = LRESULT(WINAPI*)(const MSG*);

static NativePeekMessage original_peek_message = nullptr;
static NativeDispatchMessage original_dispatch_message = nullptr;
static WNDPROC original_native_window_proc = nullptr;

static thread_local InputChainProbe* active_input_probe = nullptr;
static HMODULE pinned_audio_module = nullptr;
static HMODULE pinned_extension_module = nullptr;
static LRESULT CALLBACK input_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;

static bool extension_window_sites_match(HMODULE module) noexcept {
    const auto base = reinterpret_cast<UPtr>(module);
    ByteArray<15> entry{0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf0, 0x8b, 0x0d, 0, 0, 0, 0, 0x83, 0xec, 0x38};
    const UPtr state = base + 0xbac80;
    std::memcpy(entry.data() + 8, &state, sizeof(state));

    ByteArray<23> forwarding{0xff, 0x75, 0x08, 0xff, 0x35, 0, 0, 0, 0, 0xff, 0x15, 0, 0, 0, 0, 0x5f, 0x5e, 0x8b, 0xe5, 0x5d, 0xc2, 0x10, 0};

    const UPtr previous = base + extension_previous_proc_rva;
    const UPtr dispatch_slot = base + 0x97228;
    std::memcpy(forwarding.data() + 5, &previous, sizeof(previous));
    std::memcpy(forwarding.data() + 11, &dispatch_slot, sizeof(dispatch_slot));

    // Keep Win32 call-procedure cookies opaque; only CallWindowProc may use them
    decltype(&CallWindowProcA) actual = nullptr;
    return matches_live_bytes(module, extension_window_proc_rva, entry) && matches_live_bytes(module, 0x3ead1, forwarding) &&
        read_native_field(module, 0x97228, actual) && actual == &CallWindowProcA;
}

static LRESULT CALLBACK native_input_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    if (active_input_probe && active_input_probe->window == window && message == WM_NULL && wparam == input_probe_marker && lparam == 0) {
        if (active_input_probe->visits++ != 0) {
            return 0;
        }
    }

    return original_native_window_proc(window, message, wparam, lparam);
}

static bool probe_input_chain(HWND window, WNDPROC predecessor) noexcept {
    InputChainProbe probe{window};
    const auto previous = active_input_probe;

    const Common::ScopeExit restore_probe([previous]() noexcept {
        active_input_probe = previous;
    });

    active_input_probe = &probe;

    try {
        CallWindowProcW(predecessor, window, WM_NULL, input_probe_marker, 0);
        return probe.visits == 1;
    } catch (...) {
        return false;
    }
}

static bool audio_sites_match(HMODULE module) noexcept {
    const auto base = reinterpret_cast<UPtr>(module);
    ByteArray<24> entry{0x6a, 0xff, 0x68, 0, 0, 0, 0, 0x64, 0xa1, 0, 0, 0, 0, 0x50, 0x81, 0xec, 0xe4, 0x03, 0, 0, 0x53, 0x55, 0x56, 0x57};
    const auto handler = base + 0xdc1d8;
    std::memcpy(entry.data() + 3, &handler, sizeof(handler));
    ByteArray<30> forwarding{
        0x8b, 0xac, 0x24, 0x10, 0x04, 0, 0, 0x8b, 0x84, 0x24, 0x08, 0x04, 0, 0, 0x8b, 0x0d, 0, 0, 0, 0, 0x57, 0x55, 0x53, 0x50, 0x51, 0xe9, 0x3a, 0x17, 0, 0};
    const auto previous = base + audio_previous_proc_rva;
    std::memcpy(forwarding.data() + 16, &previous, sizeof(previous));
    return matches_live_bytes(module, audio_window_proc_rva, entry) && matches_live_bytes(module, 0x69f5b, forwarding) &&
        matches_live_bytes(module, 0x6b6b3, ByteArray<6>{0xe8, 0xa2, 0xfa, 0x64, 0, 0xc3}) && matches_live_bytes(module, 0x6b6d2, ByteArray<3>{0xc2, 0x10, 0});
}

static bool input_chain_unchanged(const WindowBinding& binding) noexcept {
    WNDPROC current = nullptr;

    if (!binding.chain_module || !binding.downstream) {
        return false;
    }

    const bool extension = binding.chain_module == pinned_extension_module;

    if (!extension && binding.chain_module != pinned_audio_module) {
        return false;
    }

    const auto slot = extension ? extension_previous_proc_rva : audio_previous_proc_rva;
    return read_native_field(binding.chain_module, slot, current) && current == binding.downstream;
}

static bool verify_extension_chain(HWND window, WNDPROC predecessor, HMODULE& module, WNDPROC& downstream) noexcept {
    ModuleReference reference;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(predecessor), &reference.module) ||
        reinterpret_cast<UPtr>(predecessor) != reinterpret_cast<UPtr>(reference.module) + extension_window_proc_rva) {
        return false;
    }

    if (reference.module != pinned_extension_module && !file_hash_matches(reference.module, verified_extension_hash)) {
        return false;
    }

    if (!extension_window_sites_match(reference.module) || !read_native_field(reference.module, extension_previous_proc_rva, downstream) || !downstream ||
        downstream == predecessor || downstream == &input_window_proc || !probe_input_chain(window, predecessor)) {
        return false;
    }

    WNDPROC after = nullptr;

    if (!read_native_field(reference.module, extension_previous_proc_rva, after) || after != downstream) {
        return false;
    }

    HMODULE pinned = nullptr;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(predecessor), &pinned)) {
        return false;
    }

    pinned_extension_module = pinned;
    module = pinned;
    return true;
}

static bool verify_audio_chain(HWND window, WNDPROC predecessor, HMODULE& module, WNDPROC& downstream) noexcept {
    ModuleReference reference;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(predecessor), &reference.module) ||
        reinterpret_cast<UPtr>(predecessor) != reinterpret_cast<UPtr>(reference.module) + audio_window_proc_rva) {
        return false;
    }

    if (reference.module != pinned_audio_module && !file_hash_matches(reference.module, "402a2b8add67bd18c5922c5aa3d552e737fe6c6903e4b2868728ad6de1d239f4")) {
        return false;
    }

    if (!audio_sites_match(reference.module) || !read_native_field(reference.module, audio_previous_proc_rva, downstream) || !downstream ||
        downstream == predecessor || downstream == &input_window_proc || !probe_input_chain(window, predecessor)) {
        return false;
    }

    WNDPROC after = nullptr;

    if (!read_native_field(reference.module, audio_previous_proc_rva, after) || after != downstream) {
        return false;
    }

    if (reference.module != pinned_audio_module) {
        HMODULE pinned = nullptr;

        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(predecessor), &pinned)) {
            return false;
        }

        pinned_audio_module = pinned;
    }

    module = reference.module;
    return true;
}

static BOOL WINAPI input_peek_message(LPMSG message, HWND window, UINT first, UINT last, UINT flags) noexcept {
    const auto& input = active_session->window_binding;
    const auto game = reinterpret_cast<UPtr>(GetModuleHandleW(nullptr));

    if (input.thread_id.load(std::memory_order_acquire) == GetCurrentThreadId() && input.window && input.previous &&
        reinterpret_cast<UPtr>(_ReturnAddress()) == game + 0x348a5d) {
        return PeekMessageW(message, window, first, last, flags);
    }

    return original_peek_message(message, window, first, last, flags);
}

static LRESULT WINAPI input_dispatch_message(const MSG* message) noexcept {
    const auto& input = active_session->window_binding;
    const auto game = reinterpret_cast<UPtr>(GetModuleHandleW(nullptr));

    if (input.thread_id.load(std::memory_order_acquire) == GetCurrentThreadId() && input.window && input.previous &&
        reinterpret_cast<UPtr>(_ReturnAddress()) == game + 0x348a82) {
        // Match the W retrieval above. Windows translates for other ANSI windows
        return DispatchMessageW(message);
    }

    return original_dispatch_message(message);
}

static LRESULT CALLBACK input_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    auto& session = *active_session;
    auto& binding = session.window_binding;
    const bool changed_chain = binding.chain_module && !input_chain_unchanged(binding);
    const auto previous = changed_chain ? binding.downstream : binding.previous;

    if (changed_chain && session.dialog && message != WM_NCDESTROY) {
        session.dialog->chain_error();
    }

    if (changed_chain && session.input && message != WM_NCDESTROY) {
        session.input->chain_error();
    }

    LRESULT result = 0;
    // Destruction must reach the predecessor and release the binding even if a
    // feature would otherwise consume this message. Snapshot before reentrancy.

    if (message != WM_NCDESTROY && session.dialog && session.dialog->message(window, message, wparam, lparam, result)) {
        return result;
    }

    if (message != WM_NCDESTROY && session.input && session.input->message(window, message, wparam, lparam, result)) {
        return result;
    }

    result = previous ? CallWindowProcW(previous, window, message, wparam, lparam) : DefWindowProcW(window, message, wparam, lparam);

    if (message == WM_LBUTTONDOWN && session.dialog) {
        session.dialog->message(window, message, wparam, lparam, result);
    }

    if (message == WM_NCDESTROY) {
        if (session.dialog) {
            session.dialog->destroyed();
        }

        if (session.input) {
            session.input->destroyed();
        }

        binding.window = nullptr;
        binding.previous = nullptr;
        binding.restore = nullptr;
        binding.restore_unicode = false;
        binding.chain_module = nullptr;
        binding.downstream = nullptr;
        session.input_binding.edit = nullptr;
        session.input_binding.owner = nullptr;
        binding.thread_id.store(0, std::memory_order_release);
    }

    return result;
}

bool owns_input_window(const WindowBinding& binding) noexcept {
    return binding.window && reinterpret_cast<WNDPROC>(GetWindowLongPtrW(binding.window, GWLP_WNDPROC)) == &input_window_proc &&
        (!binding.chain_module || input_chain_unchanged(binding));
}

bool InputAttachResult::ready() const noexcept {
    return state == InputAttachState::attached || state == InputAttachState::already_attached;
}

const char* InputAttachResult::reason() const noexcept {
    switch (state) {
    case InputAttachState::attached:
        return "Unicode window procedure attached.";
    case InputAttachState::already_attached:
        return "Unicode window procedure reused.";
    case InputAttachState::wrong_thread:
        return "Input window belongs to another thread or process, draft retained.";
    case InputAttachState::unexpected_procedure:
        return "Input window procedure is not verified DL-R1 in either A/W representation, draft retained.";
    case InputAttachState::unverified_chain:
        return "Input predecessor chain could not be verified against DL-R1, draft retained.";
    case InputAttachState::chain_changed:
        return "Input window procedure chain changed, draft retained.";
    case InputAttachState::win32_failure:
        return "Input window procedure could not be installed, draft retained.";
    default:
        return "Input device or window is unavailable, draft retained.";
    }
}

InputAttachResult attach_input_window(Session& session, InputBinding& input) noexcept {
    IDirect3DDevice9* device = nullptr;

    if (!read_native_field(input.owner, offsetof(SAMP::CInput, m_pDevice), device) || !device) {
        return {};
    }

    return attach_window(session, device);
}

static WNDPROC read_window_predecessor(HWND window) noexcept {
    return reinterpret_cast<WNDPROC>(IsWindowUnicode(window) ? GetWindowLongPtrW(window, GWLP_WNDPROC) : GetWindowLongPtrA(window, GWLP_WNDPROC));
}

InputAttachResult attach_window(Session& session, IDirect3DDevice9* device) noexcept {
    if (!device) {
        return {};
    }

    auto& input = session.window_binding;
    D3DDEVICE_CREATION_PARAMETERS parameters{};
    const auto result = device->GetCreationParameters(&parameters);

    if (FAILED(result)) {
        return {InputAttachState::unavailable, static_cast<DWORD>(result)};
    }

    const auto window = parameters.hFocusWindow;
    const auto native = reinterpret_cast<WNDPROC>(session.module_base + native_window_proc_rva);
    auto attachment = attach_input_window(input, window, native);

    if (attachment.state != InputAttachState::unexpected_procedure) {
        return attachment;
    }

    const auto predecessor = read_window_predecessor(window);
    HMODULE module = nullptr;
    WNDPROC downstream = nullptr;

    if (!verify_extension_chain(window, predecessor, module, downstream) && !verify_audio_chain(window, predecessor, module, downstream)) {
        return {InputAttachState::unverified_chain};
    }

    attachment = attach_input_window(input, window, predecessor);

    if (attachment.ready()) {
        input.chain_module = module;
        input.downstream = downstream;
        Logger::write(
            Logger::Level::info,
            "Input",
            module == pinned_extension_module ? "Verified client extension (1.0.0.136) predecessor; live forwarding reaches DL-R1 once." :
                                                "Verified audio.dll predecessor, live forwarding reaches the identified DL-R1 window procedure.");
    }

    return attachment;
}

InputAttachResult attach_input_window(WindowBinding& input, HWND window, WNDPROC expected) noexcept {
    DWORD process = 0;
    SetLastError(ERROR_SUCCESS);
    const auto thread = GetWindowThreadProcessId(window, &process);
    const auto window_error = GetLastError();

    if (!thread) {
        return {InputAttachState::unavailable, window_error};
    }

    if (thread != GetCurrentThreadId() || process != GetCurrentProcessId()) {
        return {InputAttachState::wrong_thread};
    }

    if (input.window == window && input.previous) {
        return {owns_input_window(input) ? InputAttachState::already_attached : InputAttachState::chain_changed};
    }

    if (input.window) {
        return {InputAttachState::chain_changed};
    }

    const bool unicode = IsWindowUnicode(window) != FALSE;
    SetLastError(ERROR_SUCCESS);
    const auto ansi = GetWindowLongPtrA(window, GWLP_WNDPROC);
    const auto ansi_error = GetLastError();
    SetLastError(ERROR_SUCCESS);
    const auto wide = GetWindowLongPtrW(window, GWLP_WNDPROC);
    const auto wide_error = GetLastError();
    char message[384]{};
    std::snprintf(
        message,
        sizeof(message),
        "Window attachment probe, hwnd=%p, pid=%lu, tid=%lu, unicode=%u, proc_a=%p, error_a=%lu, proc_w=%p, error_w=%lu, expected=%p.",
        static_cast<void*>(window),
        static_cast<unsigned long>(process),
        static_cast<unsigned long>(thread),
        static_cast<unsigned>(unicode),
        reinterpret_cast<void*>(ansi),
        static_cast<unsigned long>(ansi_error),
        reinterpret_cast<void*>(wide),
        static_cast<unsigned long>(wide_error),
        reinterpret_cast<void*>(expected));
    Logger::write(Logger::Level::info, "Input", message);

    if (!ansi || !wide) {
        return {InputAttachState::win32_failure, !ansi ? ansi_error : wide_error};
    }

    // A/W getters can return opaque call-procedure handles. Only a direct match
    // proves the expected native predecessor, never dereference or invoke a
    // cookie directly. CallWindowProcW handles the exact saved predecessor

    if (!expected || expected == &input_window_proc || (ansi != reinterpret_cast<LONG_PTR>(expected) && wide != reinterpret_cast<LONG_PTR>(expected))) {
        return {InputAttachState::unexpected_procedure};
    }

    SetLastError(ERROR_SUCCESS);
    const auto previous = SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&input_window_proc));
    const auto error = GetLastError();

    if (!previous) {
        return {InputAttachState::win32_failure, error};
    }

    input.window = window;
    input.previous = reinterpret_cast<WNDPROC>(previous);
    input.restore = reinterpret_cast<WNDPROC>(unicode ? wide : ansi);
    input.restore_unicode = unicode;
    input.thread_id.store(thread, std::memory_order_release);
    return {InputAttachState::attached};
}

bool rollback_input_window(WindowBinding& input) noexcept {
    if (!input.window) {
        return true;
    }

    if (input.thread_id.load(std::memory_order_acquire) != GetCurrentThreadId() || !owns_input_window(input) || !input.restore) {
        Logger::write(Logger::Level::warning, "Input", "Window rollback rejected, binding retained because SAVi does not own the current procedure.");
        return false;
    }

    SetLastError(ERROR_SUCCESS);
    const auto restored = input.restore_unicode ? SetWindowLongPtrW(input.window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(input.restore)) :
                                                  SetWindowLongPtrA(input.window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(input.restore));
    const auto error = GetLastError();

    if (!restored) {
        Logger::write_code(Logger::Level::error, "Input", "Window rollback failed, binding retained.", error);
        return false;
    }

    input.window = nullptr;
    input.previous = nullptr;
    input.restore = nullptr;
    input.restore_unicode = false;
    input.chain_module = nullptr;
    input.downstream = nullptr;
    return true;
}

// Shared keyboard, clipboard and IME

namespace {
LRESULT CALLBACK keyboard_proc(int code, WPARAM message, LPARAM data) noexcept {
    if (code == HC_ACTION && active_session) {
        if (active_session->dialog) {
            active_session->dialog->observe_key(message, *reinterpret_cast<const KBDLLHOOKSTRUCT*>(data));
        }

        if (active_session->input) {
            active_session->input->observe_key(message, *reinterpret_cast<const KBDLLHOOKSTRUCT*>(data));
        }
    }

    return CallNextHookEx(nullptr, code, message, data);
}
} // namespace

HHOOK start_keyboard_observer(Session& session, TextInputOwner owner) noexcept {
    auto& binding = session.window_binding;

    if (!binding.keyboard_hook) {
        HMODULE module = nullptr;

        if (!GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&keyboard_proc), &module)) {
            return nullptr;
        }

        binding.keyboard_hook = SetWindowsHookExW(WH_KEYBOARD_LL, &keyboard_proc, module, 0);

        if (!binding.keyboard_hook) {
            return nullptr;
        }
    }

    binding.keyboard_users |= 1u << static_cast<unsigned>(owner);
    return binding.keyboard_hook;
}

void stop_keyboard_observer(Session& session, TextInputOwner owner) noexcept {
    auto& binding = session.window_binding;
    binding.keyboard_users &= ~(1u << static_cast<unsigned>(owner));

    if (!binding.keyboard_users && binding.keyboard_hook) {
        UnhookWindowsHookEx(binding.keyboard_hook);
        binding.keyboard_hook = nullptr;
    }
}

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

// Chat history and drawing

using NativeChatRow = SAMP::CChat::ChatEntry;
static_assert(std::is_trivially_copyable_v<NativeChatRow> && std::has_unique_object_representations_v<NativeChatRow>);
static_assert(sizeof(NativeChatRow) == 0xfc && offsetof(NativeChatRow, m_nType) == 0xf0);
static_assert(offsetof(NativeChatRow, unused) == offsetof(NativeChatRow, m_szText) + sizeof(NativeChatRow::m_szText));
static_assert(offsetof(SAMP::CChat, m_entry) == 0x132);
static_assert(offsetof(SAMP::CChat, m_pScrollbar) == 0x11e && offsetof(SAMP::CChat, m_nWindowBottom) == 0x12e);
static_assert(offsetof(SAMP::CChat, m_pFontRenderer) == 0x63a2 && offsetof(SAMP::CChat, m_pTextSprite) == 0x63a6);
static_assert(offsetof(SAMP::CChat, m_nCharHeight) == 0x63e2 && offsetof(SAMP::CChat, m_nTimestampWidth) == 0x63e6);
static_assert(offsetof(SAMP::CChat, m_nMode) == 8 && offsetof(SAMP::CChat, m_bTimestamps) == 0xc);
static_assert(offsetof(SAMP::CFonts, m_pFont) == 0 && offsetof(SAMP::CFonts, m_pLittleFont) == 4);
static_assert(sizeof(SAMP::CRect) == sizeof(RECT) && std::is_trivially_copyable_v<SAMP::CRect>);
static_assert(sizeof(ChatRow) == sizeof(NativeChatRow));
static_assert(sizeof(ChatSnapshot) == sizeof(SAMP::CChat::m_entry));

using NativeChatAdd = void(__thiscall*)(SAMP::CChat*, int, const char*, const char*, DWORD, DWORD);
using NativeChatRender = void(__thiscall*)(SAMP::CChat*);
using NativeChatMessage = void(__thiscall*)(SAMP::CChat*, DWORD, const char*);
static NativeChatAdd original_chat_add = nullptr;
static NativeChatRender original_chat_render = nullptr;
static NativeChatMessage original_chat_message = nullptr;
template <class T>

static T row_value(const ChatRow& row, Size offset) noexcept {
    T value{};
    std::memcpy(&value, row.storage.data() + offset, sizeof(value));
    return value;
}

int ChatRow::type() const noexcept {
    return row_value<int>(*this, offsetof(NativeChatRow, m_nType));
}

DWORD ChatRow::text_color() const noexcept {
    return row_value<DWORD>(*this, offsetof(NativeChatRow, m_textColor));
}

DWORD ChatRow::prefix_color() const noexcept {
    return row_value<DWORD>(*this, offsetof(NativeChatRow, m_prefixColor));
}

I32 ChatRow::timestamp() const noexcept {
    return row_value<I32>(*this, offsetof(NativeChatRow, m_timestamp));
}

const char* ChatRow::prefix() const noexcept {
    return reinterpret_cast<const char*>(storage.data()) + offsetof(NativeChatRow, m_szPrefix);
}

const char* ChatRow::text() const noexcept {
    return reinterpret_cast<const char*>(storage.data()) + offsetof(NativeChatRow, m_szText);
}

bool chat_rows_match(const ChatRow& left, const ChatRow& right) noexcept {
    return left.storage == right.storage;
}

bool chat_history_matches(const ChatSnapshot& left, const ChatSnapshot& right) noexcept {
    return std::equal(left.begin(), left.end(), right.begin(), chat_rows_match);
}

bool view_chat_prefix(const ChatRow& row, std::string_view& result) noexcept {
    const char* end = static_cast<const char*>(std::memchr(row.prefix(), 0, sizeof(NativeChatRow::m_szPrefix)));

    if (!end) {
        return false;
    }

    result = {row.prefix(), static_cast<Size>(end - row.prefix())};
    return true;
}

bool view_chat_row_text(const ChatRow& row, std::string_view& result) noexcept {
    const auto* text = row.text();
    // Native player-chat suffixes can occupy the reserved bytes before m_nType.
    const auto limit = row.type() == 2 ? offsetof(NativeChatRow, m_nType) - offsetof(NativeChatRow, m_szText) : chat_text_byte_limit + 1;
    const auto* end = static_cast<const char*>(std::memchr(text, 0, limit));

    if (!end) {
        return false;
    }

    result = {text, static_cast<Size>(end - text)};
    return true;
}

bool read_chat_viewport(void* native_chat, ChatViewport& viewport) noexcept {
    const auto* chat_address = native_chat;

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_nPageSize), viewport.visible_row_count) || viewport.visible_row_count < 10 ||
        viewport.visible_row_count > native_chat_row_limit) {
        return false;
    }

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_nMode), viewport.mode) || viewport.mode < 1 || viewport.mode > 2) {
        return false;
    }

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_bTimestamps), viewport.timestamps_enabled)) {
        return false;
    }

    CDXUTScrollBar* scrollbar = nullptr;

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_pScrollbar), scrollbar) || !scrollbar) {
        return false;
    }

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_pFontRenderer), viewport.fonts) || !viewport.fonts) {
        return false;
    }

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_pTextSprite), viewport.sprite) || !viewport.sprite) {
        return false;
    }

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_nCharHeight), viewport.line_height_px) || viewport.line_height_px < 1 ||
        viewport.line_height_px > 128) {
        return false;
    }

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_nTimestampWidth), viewport.timestamp_width_px)) {
        return false;
    }

    if (!read_native_field(scrollbar, scrollbar_position_offset, viewport.first_visible_row)) {
        return false;
    }

    return viewport.first_visible_row >= 1 && viewport.first_visible_row + viewport.visible_row_count <= native_chat_row_limit;
}

bool read_chat_text_style(const Session& session, void* fonts, int chat_mode, const std::wstring& locale, Unicode::TextStyle& style) {
    SAMP::CFont* font = nullptr;

    if (!read_native_field(fonts, offsetof(SAMP::CFonts, m_pFont), font)) {
        return false;
    }

    FontDesc font_description{};
    TEXTMETRICW font_metrics{};

    if (!read_font_metrics(session, font, font_description, font_metrics)) {
        return false;
    }

    const LONG em_height_px = font_metrics.tmHeight - font_metrics.tmInternalLeading;

    if (em_height_px <= 0 || em_height_px > 128 || font_metrics.tmAscent <= 0 || font_metrics.tmAscent > font_metrics.tmHeight) {
        return false;
    }

    style.font_family = font_description.face;
    style.locale = locale;
    style.font_size = static_cast<float>(em_height_px);
    style.font_weight = font_description.weight;
    style.italic = font_description.italic != FALSE;
    style.max_height = 2048;
    style.line_height = static_cast<float>(font_metrics.tmHeight + 1);
    style.baseline = static_cast<float>(font_metrics.tmAscent);
    style.outline = chat_mode == 2;
    int screen_width_px = 0;

    if (!read_native_field(GetModuleHandleW(nullptr), gta_screen_width_rva, screen_width_px)) {
        return false;
    }

    style.shadow_offset = chat_mode == 2 ? (screen_width_px > 1280 ? 2.0f : 1.0f) : 0.0f;
    return true;
}

bool read_chat_history(void* owner, ChatSnapshot& snapshot) noexcept {
    return read_native_field(owner, offsetof(SAMP::CChat, m_entry), snapshot);
}

bool copy_chat_text(const char* source, std::array<char, 256>& storage, std::string_view& text) noexcept {
    return copy_native_string(source, storage, text);
}

bool copy_chat_prefix(const char* source, std::array<char, 25>& storage, std::string_view& text) noexcept {
    return copy_native_string(source, storage, text);
}

void insert_chat(const ChatInsertion& insertion) noexcept {
    original_chat_add(
        static_cast<SAMP::CChat*>(insertion.owner), insertion.entry_type, insertion.text, insertion.prefix, insertion.text_color, insertion.prefix_color);
}

void prepare_long_chat(void* owner, DWORD color, char* text) {
    using PrepareMessage = int(__cdecl*)(char*, int);
    reinterpret_cast<PrepareMessage>(active_session->module_base + chat_prepare_rva)(text, static_cast<int>(chat_capture_byte_limit));
    auto* chat = static_cast<SAMP::CChat*>(owner);
    chat->FilterOutInvalidChars(text);
    chat->AddEntry(SAMP::CChat::ENTRY_TYPE_INFO, text, nullptr, (color >> 8) | 0xff000000, 0);
}

bool measure_chat_prefix(const ChatViewport& viewport, const ChatRow& row, int& width) {
    using Measure = INT(WINAPI*)(void*, void*, const char*, INT, RECT*, DWORD, DWORD);
    RECT rect{};
    SAMP::CFont* font = nullptr;

    if (!read_native_field(viewport.fonts, offsetof(SAMP::CFonts, m_pFont), font) || !font) {
        return false;
    }

    if (!vtable_method<Measure>(font, 14)(font, nullptr, row.prefix(), -1, &rect, DT_CALCRECT, 0xff000000)) {
        return false;
    }

    width = rect.right - rect.left;
    return true;
}

void draw_native_chat_row(void* owner, const ChatViewport& viewport, const ChatRow& row, const std::string& timestamp, int prefix_width, RECT rect) {
    auto* chat = static_cast<SAMP::CChat*>(owner);
    auto draw = [&](const char* text, DWORD color) {
        chat->RenderEntry(text, SAMP::CRect(rect.left, rect.top, rect.right, rect.bottom), color);
    };

    if (!timestamp.empty()) {
        draw(timestamp.c_str(), row.text_color());
        rect.left = viewport.timestamp_width_px + 50;
    }

    if (row.type() == 2 && row.prefix()[0]) {
        draw(row.prefix(), row.prefix_color());
        rect.left += prefix_width + 5;
    }

    draw(row.text(), row.text_color());
}

void write_chat_bottom(void* owner, LONG bottom) noexcept {
    SIZE_T bytes_written = 0;
    const BOOL written =
        WriteProcessMemory(GetCurrentProcess(), static_cast<char*>(owner) + offsetof(SAMP::CChat, m_nWindowBottom), &bottom, sizeof(bottom), &bytes_written);
    static Logger::OnceNotice notice;

    if (!written) {
        notice.write_code(Logger::Level::warning, "Chat", "WriteProcessMemory(chat window bottom)", GetLastError());
    } else if (bytes_written != sizeof(bottom)) {
        notice.write(Logger::Level::warning, "Chat", "Chat window bottom write was incomplete.");
    }
}

static void __fastcall chat_add_hook(SAMP::CChat* chat, void*, int type, const char* text, const char* prefix, DWORD color, DWORD prefix_color) noexcept {
    auto& session = *active_session;

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.chat) {
        session.chat->add({chat, type, text, prefix, color, prefix_color});
    } else {
        original_chat_add(chat, type, text, prefix, color, prefix_color);
    }
}

static void __fastcall chat_render_hook(SAMP::CChat* chat, void*) noexcept {
    auto& session = *active_session;
    const auto caller = reinterpret_cast<UPtr>(_ReturnAddress());

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.features.chat &&
        (caller == session.module_base + chat_cached_return_rva || caller == session.module_base + chat_direct_return_rva) && session.chat &&
        session.chat->draw(chat) == DrawResult::suppress_native_draw) {
        return;
    }

    original_chat_render(chat);
}

static void __fastcall chat_message_hook(SAMP::CChat* chat, void*, DWORD color, const char* text) noexcept {
    auto& session = *active_session;
    std::array<char, 256> copy{};
    std::string_view bytes;
    // Validation/preparation follows the existing long-message bridge, independent of input.

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.long_messages && session.chat && session.chat->long_message(chat, color, text)) {
        return;
    }

    original_chat_message(chat, color, text);
}

// Chat input projection, submission and rendering

static_assert(offsetof(SAMP::CInput, m_pEditbox) == 8 && offsetof(SAMP::CInput, m_bEnabled) == 0x14e0);
static_assert(sizeof(SAMP::CInput::m_szInput) == 129 && sizeof(SAMP::CInput::m_szRecallBufffer) == 1290);

using NativeInputAction = void(__thiscall*)(SAMP::CInput*);
using NativeEditMessage = bool(__thiscall*)(void*, UINT, WPARAM, LPARAM);
using NativeEditRender = void(__thiscall*)(void*, IDirect3DDevice9*, float);
using NativeSetWide = bool(__thiscall*)(void*, const wchar_t*);
using NativeRefresh = BOOL(__cdecl*)();

static NativeInputAction original_input_open = nullptr;
static NativeInputAction original_input_close = nullptr;
static NativeInputAction original_input_process = nullptr;
static NativeInputAction original_recall_up = nullptr;
static NativeInputAction original_recall_down = nullptr;
static NativeEditMessage original_edit_message = nullptr;
static NativeEditRender original_edit_render = nullptr;
static NativeRefresh original_input_refresh = nullptr;

bool input_enabled(void* owner) noexcept {
    BOOL enabled = FALSE;
    return owner && read_native_field(owner, offsetof(SAMP::CInput, m_bEnabled), enabled) && enabled;
}

bool read_input_edit(void* owner, void*& edit) noexcept {
    return read_native_field(owner, offsetof(SAMP::CInput, m_pEditbox), edit);
}

bool project_input(const Session& session, InputBinding& binding, const std::wstring& text, Size caret, Size anchor) noexcept {
    const auto set_wide = reinterpret_cast<NativeSetWide>(session.module_base + edit_set_wide_rva);
    const int caret_index = static_cast<int>(caret), anchor_index = static_cast<int>(anchor), first_visible = 0;
    return set_wide(static_cast<U8*>(binding.edit) + edit_buffer_offset, text.c_str()) && write_native_field(binding.edit, edit_caret_offset, caret_index) &&
        write_native_field(binding.edit, edit_anchor_offset, anchor_index) && write_native_field(binding.edit, 0x122, first_visible);
}

void close_input(void* owner) {
    static_cast<SAMP::CInput*>(owner)->Close();
}

void scroll_chat_to_bottom() {
    if (auto* chat = SAMP::RefChat()) {
        chat->ScrollToBottom();
    }
}

const char* prepare_submission(const Session& session, void* native_owner, const std::string& bytes, InputSubmission& submission) {
    auto* owner = static_cast<SAMP::CInput*>(native_owner);
    SAMP::CMDPROC handler = nullptr;
    std::string parameters;
    const bool command = bytes.front() == '/';

    if (command) {
        const auto space = bytes.find(' ');
        const auto name = bytes.substr(1, space == std::string::npos ? space : space - 1);
        handler = owner->GetCommandHandler(name.c_str());

        if (handler) {
            if (bytes.size() > 128) {
                return "Native client commands accept at most 128 UTF-8 bytes, draft retained.";
            }

            if (space != std::string::npos) {
                parameters = bytes.substr(space + 1);
            }
        }
    }

    if (!handler) {
        auto* netgame = SAMP::RefNetGame();
        int state = 0;

        if (!read_native_field(netgame, offsetof(SAMP::CNetGame, m_nGameState), state) || state != SAMP::CNetGame::GAME_MODE_CONNECTED) {
            return "Client is not connected, draft retained.";
        }

        if (!command &&
            (!read_native_field(owner, offsetof(SAMP::CInput, m_pDefaultCommand), handler) ||
                reinterpret_cast<UPtr>(handler) != session.module_base + default_command_rva)) {
            return "Default chat sender differs from verified DL-R1, draft retained.";
        }
    }

    submission.route = command ? (handler ? InputRoute::local_command : InputRoute::server_command) : InputRoute::chat;
    submission.handler = handler;
    submission.parameters = std::move(parameters);
    return nullptr;
}

void dispatch_submission(void* native_owner, const std::string& bytes, const InputSubmission& submission) {
    if (submission.route == InputRoute::server_command) {
        static_cast<SAMP::CInput*>(native_owner)->Send(bytes.c_str());
    } else {
        submission.handler(submission.route == InputRoute::local_command ? submission.parameters.c_str() : bytes.c_str());
    }
}

bool read_input_render_context(const Session& session, void* edit, const std::wstring& locale, InputRenderContext& context) {
    void* dialog = nullptr;
    void* manager = nullptr;
    void* font_indices = nullptr;
    void* fonts = nullptr;
    void* node = nullptr;
    void* font = nullptr;
    unsigned index = 0;
    FontDesc description{};
    TEXTMETRICW metrics{};

    if (!read_native_field(edit, 0x18, dialog) || !read_native_field(edit, 0x68, context.text_rect) || !read_native_field(edit, 0x127, context.colors) ||
        !read_native_field(dialog, 0x13a, manager) || !read_native_field(manager, 4, context.sprite) || !context.sprite ||
        !read_native_field(dialog, 0x152, font_indices) || !read_native_field(font_indices, 0, index) || index > 16 ||
        !read_native_field(manager, 0x14, fonts) || !read_native_field(fonts, index * sizeof(void*), node) || !read_native_field(node, MAX_PATH, font) ||
        !read_font_metrics(session, font, description, metrics)) {
        return false;
    }

    int x = 0, y = 0, caption_height = 0;
    bool caption = false;

    if (!read_native_field(dialog, 0x116, x) || !read_native_field(dialog, 0x11a, y) || !read_native_field(dialog, 0x14, caption) ||
        !read_native_field(dialog, 0x126, caption_height)) {
        return false;
    }

    OffsetRect(&context.text_rect, x, y + (caption ? caption_height : 0));

    if (context.text_rect.right <= context.text_rect.left || context.text_rect.bottom <= context.text_rect.top || metrics.tmHeight <= 0 ||
        metrics.tmHeight > 128) {
        return false;
    }

    auto& style = context.style;
    style.font_family = description.face;
    style.font_size = static_cast<float>(std::abs(description.height));
    style.font_weight = description.weight;
    style.italic = description.italic != 0;
    style.locale = locale;
    style.shadow_offset = 0;
    style.max_width = 16380;
    style.max_height = 256;
    style.hit_testing = true;
    return true;
}

static void __fastcall input_open_hook(SAMP::CInput* owner, void*) noexcept {
    original_input_open(owner);
    auto& session = *active_session;

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.features.input && session.input) {
        session.input->open(owner);
    }
}

static void __fastcall input_close_hook(SAMP::CInput* owner, void*) noexcept {
    auto& session = *active_session;

    if (session.input) {
        session.input->close(owner);
    }

    original_input_close(owner);
}

static void __fastcall input_process_hook(SAMP::CInput* owner, void*) noexcept {
    auto& session = *active_session;

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.features.input && session.input) {
        session.input->process(owner);
    } else {
        original_input_process(owner);
    }
}

static void __fastcall input_recall_up_hook(SAMP::CInput* owner, void*) noexcept {
    auto& session = *active_session;

    if (!session.input || !session.input->recall(owner, true)) {
        original_recall_up(owner);
    }
}

static void __fastcall input_recall_down_hook(SAMP::CInput* owner, void*) noexcept {
    auto& session = *active_session;

    if (!session.input || !session.input->recall(owner, false)) {
        original_recall_down(owner);
    }
}

static BOOL __cdecl input_refresh_hook() noexcept {
    auto& session = *active_session;
    auto& input = session.window_binding;
    const auto thread = input.thread_id.load(std::memory_order_acquire);

    if (thread && thread != GetCurrentThreadId()) {
        static Logger::OnceNotice wrong_thread;
        wrong_thread.write(Logger::Level::warning, "Input", "Window procedure refresh outside the input thread rejected.");
        return FALSE;
    }

    if (input.window && input.previous) {
        if (!owns_input_window(input)) {
            if (session.input) {
                session.input->chain_error();
            }

            return FALSE;
        }

        return TRUE;
    }

    return original_input_refresh();
}

static bool __fastcall edit_message_hook(void* edit, void*, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    auto& session = *active_session;
    LRESULT result = 0;

    if (session.dialog && session.dialog->owns_edit(edit) && session.dialog->message(session.window_binding.window, message, wparam, lparam, result)) {
        return true;
    }

    if (edit == session.input_binding.edit && session.input && session.input->message(session.window_binding.window, message, wparam, lparam, result)) {
        return true;
    }

    return original_edit_message(edit, message, wparam, lparam);
}

static void __fastcall edit_render_hook(void* edit, void*, IDirect3DDevice9* device, float elapsed) noexcept {
    auto& session = *active_session;

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.input && session.input->render(edit, device, elapsed)) {
        return;
    }

    original_edit_render(edit, device, elapsed);
}

InputFrame::~InputFrame() noexcept {
    if (target_) {
        write_native_field(target_, 0x127, colors_);
    }
}

InputFrameResult InputFrame::draw(IDirect3DDevice9* device, float elapsed) {
    const std::array<DWORD, 4> transparent{};

    if (!write_native_field(edit_, 0x127, transparent)) {
        return InputFrameResult::unavailable;
    }

    target_ = edit_;
    original_edit_render(edit_, device, elapsed);
    const bool restored = write_native_field(edit_, 0x127, colors_);

    if (restored) {
        target_ = nullptr;
    }

    const auto flushed = flush_sprite(sprite_);
    return restored && SUCCEEDED(flushed) ? InputFrameResult::ready : InputFrameResult::failed;
}

bool input_sprite_matches(void* sprite, IDirect3DDevice9* device) {
    Microsoft::WRL::ComPtr<IDirect3DDevice9> actual;
    return SUCCEEDED(vtable_method<SpriteGetDevice>(sprite, 3)(sprite, actual.GetAddressOf())) && actual.Get() == device;
}

// Dialog capture, layout and native controls

namespace {
struct DialogDispatch {
    void* owner = nullptr;
    bool showing = false;
    bool drawing = false;
    const DialogResponse* response = nullptr;
    std::array<char, 0x29e> item{};
};

using NativeDialogShow = void(__thiscall*)(void*, int, int, const char*, const char*, const char*, const char*, BOOL);
using NativeDialogAction = void(__thiscall*)(void*);
using NativeDialogClose = void(__thiscall*)(void*, char);
using NativeDialogWidth = int(__thiscall*)(void*, const char*);
using NativeFontDraw = int(WINAPI*)(void*, void*, const char*, int, RECT*, DWORD, DWORD);
using NativeEditText = const char*(__thiscall*)(void*);
using NativeListItem = void*(__thiscall*)(void*, int);
using NativeDialogEditRender = void(__thiscall*)(void*, IDirect3DDevice9*, float);

NativeDialogShow original_dialog_show = nullptr;
NativeDialogAction original_dialog_hide = nullptr, original_dialog_draw = nullptr, original_dialog_recalc = nullptr;
NativeDialogClose original_dialog_close = nullptr;
NativeDialogWidth original_dialog_width = nullptr;
NativeFontDraw original_font_draw = nullptr;
NativeEditText original_edit_text = nullptr;
NativeListItem original_list_item = nullptr;
NativeDialogEditRender original_dialog_edit_render = nullptr;
thread_local DialogDispatch* dialog_dispatch = nullptr;
class DialogScope {
    public:
    explicit DialogScope(DialogDispatch& dispatch) noexcept : previous_(dialog_dispatch) {
        dialog_dispatch = &dispatch;
    }

    ~DialogScope() {
        dialog_dispatch = previous_;
    }

    private:
    DialogDispatch* previous_;
};

bool dialog_is_scoped() noexcept {
    return active_session && active_session->hooks_are_active.load(std::memory_order_acquire) && active_session->features.dialog && active_session->dialog &&
        dialog_dispatch && active_session->dialog->owns(dialog_dispatch->owner);
}
} // namespace

static NativeLabelDraw original_extension_dialog_body = nullptr;

bool copy_dialog_text(const char* source, Size limit, std::string& text) {
    if (!source || limit > 4095) {
        return false;
    }

    std::array<char, 4096> bytes{};
    Size copied = 0;

    while (copied <= limit) {
        const auto address = reinterpret_cast<UPtr>(source) + copied;
        const Size count = std::min(limit + 1 - copied, 4096u - (address & 4095u));
        SIZE_T read = 0;

        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), bytes.data() + copied, count, &read) || read != count) {
            return false;
        }

        if (const auto* terminator = static_cast<const char*>(std::memchr(bytes.data() + copied, 0, count))) {
            text.assign(bytes.data(), static_cast<Size>(terminator - bytes.data()));
            return true;
        }

        copied += count;
    }

    return false;
}

bool dialog_edit_focused(void* edit) noexcept {
    bool focused = false;
    return read_native_field(edit, 6, focused) && focused;
}

bool read_dialog_view(const Session& session, void* owner, DialogView& view) noexcept {
    void* current = nullptr;

    if (!owner || !read_native_field(reinterpret_cast<void*>(session.module_base), 0x2ac9e0, current) || current != owner) {
        return false;
    }

    view = {};
    view.owner = owner;
    int x = 0, y = 0, width = 0, height = 0;
    BOOL active = FALSE;

    if (!read_native_field(owner, 0, view.device) || !read_native_field(owner, 4, x) || !read_native_field(owner, 8, y) ||
        !read_native_field(owner, 0xc, width) || !read_native_field(owner, 0x10, height) || !read_native_field(owner, 0x18, view.button_height) ||
        !read_native_field(owner, 0x1c, view.gui) || !read_native_field(owner, 0x20, view.list) || !read_native_field(owner, 0x24, view.edit) ||
        !read_native_field(owner, 0x28, active) || !read_native_field(owner, 0x2c, view.style) || !read_native_field(owner, 0x30, view.id) || !view.gui ||
        !read_native_field(view.gui, 0x126, view.caption_height)) {
        return false;
    }

    view.active = active != FALSE;
    void* fonts = nullptr;

    if (read_native_field(reinterpret_cast<void*>(session.module_base), 0x2aca2c, fonts)) {
        read_native_field(fonts, 4, view.body_font);
    }

    void* chat_input = nullptr;
    view.obscured = !read_native_field(reinterpret_cast<void*>(session.module_base), 0x2aca14, chat_input) || input_enabled(chat_input);
    void* scoreboard = nullptr;
    BOOL scoreboard_enabled = FALSE;

    if (!read_native_field(reinterpret_cast<void*>(session.module_base), 0x2ac9dc, scoreboard) ||
        (scoreboard && !read_native_field(scoreboard, 0, scoreboard_enabled))) {
        view.obscured = true;
    } else {
        view.obscured |= scoreboard_enabled != FALSE;
    }

    view.rect = {x, y, x + width, y + height};

    if (view.edit && !read_native_field(view.edit, 0x14, view.edit_height)) {
        return false;
    }

    if (view.list && (view.style == 2 || view.style >= 4)) {
        if (!read_native_field(view.list, 0x10f, view.list_text_rect) || !read_native_field(owner, 0x28d, view.column_widths)) {
            return false;
        }

        OffsetRect(&view.list_text_rect, x, y + view.caption_height);
        view.selected_row = reinterpret_cast<int(__thiscall*)(void*, int)>(session.module_base + 0x888f0)(view.list, -1);
    }

    return true;
}

bool read_dialog_style(const Session& session, void* font, const std::wstring& locale, Unicode::TextStyle& style) noexcept {
    try {
        FontDesc description{};
        TEXTMETRICW metrics{};

        if (!read_font_metrics(session, font, description, metrics) || metrics.tmHeight <= 0 || metrics.tmHeight > 128) {
            return false;
        }

        style.font_family = description.face;
        style.font_size = static_cast<float>(std::abs(description.height));
        style.font_weight = description.weight;
        style.italic = description.italic != FALSE;
        style.locale = locale;
        style.line_height = static_cast<float>(metrics.tmHeight);
        style.baseline = static_cast<float>(metrics.tmAscent);
        style.tab_stop_px = static_cast<float>(metrics.tmAveCharWidth * 8);
        style.shadow_offset = 0;
        return true;
    } catch (...) {
        return false;
    }
}

bool read_dialog_font(const Session& session, void* gui, unsigned index, void*& font) noexcept {
    if (!gui || index > 16) {
        return false;
    }

    const auto node = reinterpret_cast<void*(__thiscall*)(void*, unsigned)>(session.module_base + 0x86b40)(gui, index);
    return read_native_field(node, MAX_PATH, font) && font;
}

bool apply_dialog_layout(const Session& session, const DialogView& view, const DialogLayout& layout) noexcept {
    if (!write_native_field(view.owner, 0xc, layout.width) || !write_native_field(view.owner, 0x10, layout.height) ||
        !write_native_field(view.owner, 0x14, layout.button_width) || !write_native_field(view.owner, 0x3c, layout.body_height) ||
        !write_native_field(view.owner, 0x28d, layout.column_widths)) {
        return false;
    }

    void* controls = nullptr;
    int count = 0;

    if (!read_native_field(view.gui, 0x15e, controls) || !read_native_field(view.gui, 0x162, count) || count < 0 || count > 128) {
        return false;
    }

    for (int i = 0; i < count; ++i) {
        void* control = nullptr;
        int id = 0;

        if (!read_native_field(controls, i * sizeof(void*), control) || !read_native_field(control, 0x2c, id)) {
            return false;
        }

        if ((id == 20 || id == 21) && !write_native_field(control, 0x10, layout.button_width)) {
            return false;
        }
    }

    if (view.style == 2 || view.style >= 4) {
        const int header = layout.header_height;
        const int width = layout.width - 10;
        const int height = std::max(1, layout.height - view.caption_height - view.button_height - header - 15);
        const int x = 5, y = header + 5;
        std::array<int, 3> columns{layout.column_widths[0], layout.column_widths[1], layout.column_widths[2]};

        if (!write_native_field(view.list, 8, x) || !write_native_field(view.list, 0xc, y) || !write_native_field(view.list, 0x10, width) ||
            !write_native_field(view.list, 0x14, height) || !write_native_field(view.list, 0x51, columns)) {
            return false;
        }

        reinterpret_cast<void(__thiscall*)(void*)>(session.module_base + 0x88700)(view.list);
    }

    return true;
}

bool synchronize_dialog_rows(
    const Session&, const DialogView& view, const std::vector<std::vector<std::string>>& rows, const std::vector<std::string>& headers) noexcept {
    for (Size row = 0; row < rows.size(); ++row) {
        void* item = original_list_item(view.list, static_cast<int>(row));

        if (!item) {
            return false;
        }

        for (Size column = 0; column < rows[row].size(); ++column) {
            const auto& bytes = rows[row][column];
            const Size capacity = column ? 129 : 257;
            const UPtr offset = column ? 0x101 + (column - 1) * 129 : 0;

            if (bytes.size() >= capacity) {
                return false;
            }

            std::array<char, 257> storage{};
            std::memcpy(storage.data(), bytes.data(), bytes.size());
            SIZE_T written = 0;

            if (!WriteProcessMemory(GetCurrentProcess(), static_cast<U8*>(item) + offset, storage.data(), capacity, &written) || written != capacity) {
                return false;
            }
        }
    }

    for (Size i = 0; i < headers.size(); ++i) {
        std::array<char, 129> title{};
        std::memcpy(title.data(), headers[i].data(), headers[i].size());

        if (!write_native_field(view.owner, 0x89 + i * 129, title)) {
            return false;
        }
    }

    return true;
}

static void __fastcall dialog_show_hook(
    void* owner, void*, int id, int style, const char* caption, const char* body, const char* button1, const char* button2, BOOL server_side) noexcept {
    auto& session = *active_session;

    try {
        DialogRequest request{owner, id, style, server_side != FALSE};
        DialogView view;

        if (session.hooks_are_active.load(std::memory_order_acquire) && session.dialog && read_dialog_view(session, owner, view) &&
            copy_dialog_text(caption, 64, request.caption) && copy_dialog_text(body, 4095, request.body) && copy_dialog_text(button1, 255, request.button1) &&
            copy_dialog_text(button2, 255, request.button2)) {
            UnicodeDialog::Model model;

            if (UnicodeDialog::Model::capture(request, model) && session.dialog->capture(std::move(request))) {
                // Native parsing uses bounded placeholders. Owned cells are copied back
                // afterwards, avoiding legacy 129/256-byte stack copies and byte splits.
                std::string placeholder;
                const auto add_row = [&](const std::vector<std::string>& row) {
                    if (!placeholder.empty()) {
                        placeholder.push_back('\n');
                    }

                    for (Size column = 0; column < row.size(); ++column) {
                        if (column) {
                            placeholder.push_back('\t');
                        }

                        placeholder.push_back('x');
                    }
                };

                if (!model.headers.empty()) {
                    add_row(model.headers);
                }

                for (const auto& row : model.rows) {
                    add_row(row);
                }

                DialogDispatch dispatch{owner, true};
                DialogScope scope(dispatch);
                original_dialog_show(owner, id, style, caption, style == 2 || style >= 4 ? placeholder.c_str() : body, button1, button2, server_side);
                session.dialog->shown(owner);
                return;
            }
        }
    } catch (...) {
        Logger::write(Logger::Level::warning, "Dialog", "UTF-8 dialog capture unavailable, native dialog retained.");
    }

    if (session.dialog) {
        if (session.dialog->owns(owner)) {
            session.dialog->hidden(owner);
        }
    }

    original_dialog_show(owner, id, style, caption, body, button1, button2, server_side);
}

static void __fastcall dialog_hide_hook(void* owner, void*) noexcept {
    if (active_session->dialog) {
        active_session->dialog->hidden(owner);
    }

    original_dialog_hide(owner);
}

static void __fastcall dialog_draw_hook(void* owner, void*) noexcept {
    DialogDispatch dispatch{owner, false, true};
    DialogScope scope(dispatch);
    original_dialog_draw(owner);
}

static void __fastcall dialog_recalc_hook(void* owner, void*) noexcept {
    auto& session = *active_session;

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.dialog && session.dialog->owns(owner)) {
        DialogLayout layout;
        DialogView view;

        if (session.dialog->layout(layout) && read_dialog_view(session, owner, view)) {
            apply_dialog_layout(session, view, layout);
        }
    }

    original_dialog_recalc(owner);
}

static int WINAPI dialog_font_hook(void* font, void* sprite, const char* bytes, int count, RECT* rect, DWORD flags, DWORD color) noexcept {
    if (dialog_is_scoped() && rect && !dialog_dispatch->response) {
        DialogTextDraw draw{font, sprite, bytes, count, *rect, flags, color};
        draw.body = dialog_dispatch->showing && (flags & DT_EXPANDTABS) && !(flags & DT_SINGLELINE);
        int height = 0, width = 0;

        if (active_session->dialog->text(draw, height, &width)) {
            if (flags & DT_CALCRECT) {
                rect->right = rect->left + width;
                rect->bottom = rect->top + height;
            }

            return height;
        }
    }

    return original_font_draw(font, sprite, bytes, count, rect, flags, color);
}

static int __fastcall dialog_width_hook(void* owner, void*, const char* bytes) noexcept {
    auto& session = *active_session;

    if (session.dialog && session.dialog->owns(owner)) {
        DialogView view;
        void* font = nullptr;
        int height = 0, width = 0;

        if (read_dialog_view(session, owner, view) && read_dialog_font(session, view.gui, 1, font) &&
            session.dialog->text({font, nullptr, bytes, -1, {}, DT_CALCRECT | DT_SINGLELINE, 0xffffffff}, height, &width)) {
            return width;
        }

        return 0; // Never send owned cells through the native 129-byte stack copy.
    }

    return original_dialog_width(owner, bytes);
}

static const char* __fastcall dialog_edit_text_hook(void* edit, void*) noexcept {
    if (dialog_is_scoped() && dialog_dispatch->response) {
        DialogView view;

        if (read_dialog_view(*active_session, dialog_dispatch->owner, view) && view.edit == edit) {
            return dialog_dispatch->response->bytes.c_str();
        }
    }

    return original_edit_text(edit);
}

static void* __fastcall dialog_list_item_hook(void* list, void*, int index) noexcept {
    if (dialog_is_scoped() && dialog_dispatch->response && dialog_dispatch->response->selected_row == index) {
        DialogView view;

        if (read_dialog_view(*active_session, dialog_dispatch->owner, view) && view.list == list) {
            std::memcpy(dialog_dispatch->item.data(), dialog_dispatch->response->bytes.c_str(), dialog_dispatch->response->bytes.size() + 1);
            return dialog_dispatch->item.data();
        }
    }

    return original_list_item(list, index);
}

static void __fastcall dialog_close_hook(void* owner, void*, char button) noexcept {
    auto& session = *active_session;

    if (!session.dialog || !session.dialog->owns(owner)) {
        original_dialog_close(owner, button);
        return;
    }

    DialogResponse response;

    if (!session.dialog->response(button, response)) {
        return;
    }

    DialogDispatch dispatch{owner, false, false, &response};
    DialogScope scope(dispatch);
    original_dialog_close(owner, button);
}

void close_dialog(void* owner, char button) {
    dialog_close_hook(owner, nullptr, button);
}

static void __fastcall dialog_edit_render_hook(void* edit, void*, IDirect3DDevice9* device, float elapsed) noexcept {
    if (active_session->dialog && active_session->dialog->render(edit, device, elapsed)) {
        return;
    }

    original_dialog_edit_render(edit, device, elapsed);
}

static bool dialog_sites_match(HMODULE module) noexcept {
    constexpr std::array sites = {
        NativeSite{0x6fa50, {0x83, 0xec, 0x10, 0x53, 0x56, 0x57, 0x8b, 0x7c}},
        NativeSite{0x6f2a0, {0x56, 0x6a, 0x00, 0x8b, 0xf1, 0x8b, 0x0d, 0x3c}},
        NativeSite{0x700d0, {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x6a, 0xff}},
        NativeSite{0x6f2d0, {0x83, 0xec, 0x14, 0x53, 0x55, 0x56, 0x57, 0x8b}},
        NativeSite{0x6ef40, {0x83, 0xec, 0x10, 0x53, 0x55, 0x56, 0x8b, 0xf1}},
        NativeSite{0x6f120, {0x81, 0xec, 0x98, 0x00, 0x00, 0x00, 0x8b, 0x49}},
        NativeSite{0x73680, {0x8b, 0x44, 0x24, 0x08, 0x85, 0xc0, 0x0f, 0x84}},
        NativeSite{0x850d0, {0x8b, 0x49, 0x4d, 0x51, 0xe8, 0x87, 0xff, 0xff}},
        NativeSite{0x8a440, {0x8b, 0x44, 0x24, 0x04, 0x85, 0xc0, 0x7c, 0x14}},
        NativeSite{0x90230, {0x83, 0xec, 0x10, 0x56, 0x8b, 0xf1, 0x8a, 0x46}},
        NativeSite{0x86b40, {0x8b, 0x81, 0x3a, 0x01, 0x00, 0x00, 0x85, 0xc0}},
        NativeSite{0x88700, {0x53, 0x55, 0x56, 0x57, 0x8b, 0xf1, 0xe8, 0x95}},
        NativeSite{0x85130, {0x53, 0x55, 0x56, 0x57, 0x8b, 0xf1, 0xe8, 0x65}},
        NativeSite{0x888f0, {0x8b, 0x44, 0x24, 0x04, 0x83, 0xf8, 0xff, 0x7d}},
        NativeSite{edit_render_rva, {0x83, 0xec, 0x2c, 0x56, 0x8b, 0xf1, 0x8a, 0x46}},
        NativeSite{edit_set_wide_rva, {0x53, 0x8b, 0x5c, 0x24, 0x08, 0x56, 0x57, 0x53}},
    };

    for (const auto& site : sites) {
        if (!matches_live_bytes(module, site.rva, site.bytes)) {
            return false;
        }
    }

    return matches_live_bytes(module, little_draw_rva, little_draw_bytes);
}

static bool draw_owned_dialog_text(void* fonts, void* sprite, const char* text, RECT rect, int flags, DWORD color, BOOL shadow) noexcept {
    if (!dialog_is_scoped() || !dialog_dispatch->drawing) {
        return false;
    }

    void* font = nullptr;
    int height = 0;

    if (!read_native_field(fonts, 4, font)) {
        return false;
    }

    DialogTextDraw draw{font, sprite, text, -1, rect, static_cast<DWORD>(flags), color, shadow != FALSE, (flags & DT_EXPANDTABS) != 0};
    return active_session->dialog->text(draw, height);
}

static void __fastcall extension_dialog_body_hook(
    SAMP::CFonts* fonts, void*, ID3DXSprite* sprite, const char* text, RECT rect, int flags, DWORD color, BOOL shadow) noexcept {
    if (!draw_owned_dialog_text(fonts, sprite, text, rect, flags, color, shadow)) {
        original_extension_dialog_body(fonts, sprite, text, rect, flags, color, shadow);
    }
}

static bool extension_dialog_sites_match(HMODULE module) noexcept {
    ByteArray<12> entry{0x55, 0x8b, 0xec, 0x6a, 0xff, 0x68, 0, 0, 0, 0, 0x64, 0xa1};
    const auto handler = reinterpret_cast<UPtr>(module) + 0x92a2e;
    std::memcpy(entry.data() + 6, &handler, sizeof(handler));
    return matches_live_bytes(module, 0x334f0, entry);
}

// Projected label drawing

struct ExtensionLabelBatch {
    void* sprite = nullptr;
    BOOL shadow = FALSE;
};

using ExtensionLabelProject = void(__thiscall*)(void*, const void*, const char*, DWORD, BOOL, int);
using ExtensionLabelFont = int(__thiscall*)(void*, void*, const char*, int, RECT*, DWORD, DWORD, int, int);

static NativeLabelDraw original_label_draw = nullptr;

static ExtensionLabelProject original_extension_label_project = nullptr;
static ExtensionLabelFont original_extension_label_font = nullptr;
static thread_local const ExtensionLabelBatch* extension_label_batch = nullptr;

bool read_label_style(const Session& session, void* fonts, BOOL draw_shadow, const std::wstring& locale, Unicode::TextStyle& style) {
    static Logger::OnceNotice font_notice;
    SAMP::CFont* font = nullptr;

    if (!read_native_field(fonts, offsetof(SAMP::CFonts, m_pLittleFont), font)) {
        return false;
    }

    FontDesc font_description{};
    TEXTMETRICW font_metrics{};

    if (!read_font_metrics(session, font, font_description, font_metrics)) {
        font_notice.write(Logger::Level::warning, "Labels", "Native label font dispatch or metrics unavailable, native text retained.");
        return false;
    }

    const LONG em_height_px = font_metrics.tmHeight - font_metrics.tmInternalLeading;

    if (em_height_px <= 0 || em_height_px > 128) {
        font_notice.write(Logger::Level::warning, "Labels", "Native label font height outside the verified range, native text retained.");
        return false;
    }

    style.font_family = font_description.face;
    style.locale = locale;
    style.font_size = static_cast<float>(em_height_px);
    style.font_weight = font_description.weight;
    style.italic = font_description.italic != FALSE;
    style.max_width = 2048;
    style.max_height = 2048;
    style.centered = true;
    style.outline = draw_shadow != FALSE;
    style.shadow_offset = draw_shadow ? 1.0f : 0.0f;
    return true;
}

// ScrCreate3DTextLabel passes 2048 to DecodeString (local RVA 0xf709)
// Its NUL-terminated output is copied into native pool-owned storage
bool copy_label_text(const char* text, std::array<char, label_byte_limit + 1>& storage, std::string_view& bytes) noexcept {
    return copy_native_string(text, storage, bytes);
}

static void __fastcall extension_label_project_hook(
    void* renderer, void*, const void* position, const char* text, DWORD color, BOOL shadow, int placement) noexcept {
    ExtensionLabelBatch batch;
    batch.shadow = shadow;
    read_native_field(renderer, 0xc, batch.sprite);
    const auto previous = extension_label_batch;

    Common::ScopeExit restore([previous]() noexcept {
        extension_label_batch = previous;
    });

    extension_label_batch = &batch;
    original_extension_label_project(renderer, position, text, color, shadow, placement);
}

static int __fastcall extension_label_font_hook(
    void* font, void*, void* unused, const char* text, int count, RECT* rect, DWORD flags, DWORD color, int a, int b) noexcept {
    auto& session = *active_session;
    void* sprite = nullptr;
    void* fonts = nullptr;
    const auto caller = reinterpret_cast<UPtr>(_ReturnAddress());

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.features.labels && session.extension_base && session.labels &&
        extension_label_batch && extension_label_batch->sprite && rect && flags == 0x101 && caller == session.extension_base + 0x44853 &&
        read_native_field(font, 0x1144, sprite) && sprite == extension_label_batch->sprite &&
        read_native_field(reinterpret_cast<void*>(session.module_base), 0x2aca2c, fonts) &&
        session.labels->draw({fonts, sprite, text, *rect, color, extension_label_batch->shadow})) {
        return 0;
    }

    return original_extension_label_font(font, unused, text, count, rect, flags, color, a, b);
}

static bool extension_label_sites_match(HMODULE module) noexcept {
    return matches_live_bytes(module, 0x44700, ByteArray<12>{0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x83, 0xec, 0x1c, 0x8d, 0x14, 0x24}) &&
        matches_live_bytes(module, 0x231b0, ByteArray<9>{0x55, 0x8b, 0xec, 0x81, 0xec, 0x84, 0x01, 0, 0}) &&
        matches_live_bytes(module, 0x4484e, ByteArray<5>{0xe8, 0x5d, 0xe9, 0xfd, 0xff}) &&
        matches_live_bytes(module, 0x445f0, ByteArray<14>{0x8b, 0x43, 0x0c, 0x83, 0xc4, 0x08, 0x8b, 0x08, 0x6a, 0x10, 0x50, 0xff, 0x51, 0x20}) &&
        matches_live_bytes(module, 0x44682, ByteArray<9>{0x8b, 0x43, 0x0c, 0x50, 0x8b, 0x08, 0xff, 0x51, 0x2c});
}

static void __fastcall label_draw_hook(
    SAMP::CFonts* fonts, void*, ID3DXSprite* sprite, const char* text, RECT rect, int flags, DWORD color, BOOL shadow) noexcept {
    auto& session = *active_session;
    const auto caller = reinterpret_cast<UPtr>(_ReturnAddress());

    if (draw_owned_dialog_text(fonts, sprite, text, rect, flags, color, shadow)) {
        return;
    }

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.features.labels && sprite && flags == 0x101 &&
        caller == session.module_base + label_font_return_rva && session.labels && session.labels->draw({fonts, sprite, text, rect, color, shadow})) {
        return;
    }

    original_label_draw(fonts, sprite, text, rect, flags, color, shadow);
}

// Device events and hook installation

using NativeDeviceEvent = void(__thiscall*)(SAMP::CFonts*);
static NativeDeviceEvent original_fonts_lost = nullptr, original_fonts_reset = nullptr;

bool hook_call_succeeded(int status, const char* operation, UPtr rva) noexcept {
    if (status == MH_OK) {
        return true;
    }

    std::array<char, 256> diagnostic{};

    if (rva != 0) {
        std::snprintf(
            diagnostic.data(),
            diagnostic.size(),
            "%s at samp.dll+0x%08lx: %s",
            operation,
            static_cast<unsigned long>(rva),
            MH_StatusToString(static_cast<MH_STATUS>(status)));
    } else {
        std::snprintf(diagnostic.data(), diagnostic.size(), "%s: %s", operation, MH_StatusToString(static_cast<MH_STATUS>(status)));
    }

    Logger::write_code(Logger::Level::error, "Hooks", diagnostic.data(), static_cast<U32>(status));
    return false;
}

static void* hook_address(const Session& session, const HookBinding& hook) noexcept {
    return hook.target ? hook.target : reinterpret_cast<void*>(session.module_base + hook.rva);
}

bool HookSet::create(Session& session, HookBinding hook) {
    if (count == entries.size()) {
        Logger::write(Logger::Level::error, "Hooks", "Hook capacity exhausted, group rejected.");
        return false;
    }

    if (!hook_call_succeeded(MH_CreateHook(hook_address(session, hook), hook.replacement, hook.original), "MH_CreateHook", hook.rva)) {
        return false;
    }

    entries[count++] = hook;
    return true;
}

void HookSet::rollback(Session& session, Size start) noexcept {
    while (count > start) {
        MH_RemoveHook(hook_address(session, entries[--count]));
    }
}

static void __fastcall fonts_lost_hook(SAMP::CFonts* fonts, void*) noexcept {
    auto& session = *active_session;

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.rendering) {
        session.rendering->lost();
    }

    original_fonts_lost(fonts);

    if (session.hooks_are_active.load(std::memory_order_acquire)) {
        Logger::write(Logger::Level::info, "Device", "Native device lost, Unicode textures invalidated.");
    }
}

static void __fastcall fonts_reset_hook(SAMP::CFonts* fonts, void*) noexcept {
    original_fonts_reset(fonts);
    auto& session = *active_session;

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.rendering) {
        session.rendering->reset();
        Logger::write(Logger::Level::info, "Device", "Native device reset, Unicode upload will resume lazily.");
    }
}

// Hook groups

bool register_device_hooks(Session& session, HookSet& hooks) {
    return hooks.create(session, {fonts_lost_rva, reinterpret_cast<void*>(&fonts_lost_hook), reinterpret_cast<void**>(&original_fonts_lost)}) &&
        hooks.create(session, {fonts_reset_rva, reinterpret_cast<void*>(&fonts_reset_hook), reinterpret_cast<void**>(&original_fonts_reset)});
}

void register_label_hooks(Session& session, HookSet& hooks) {
    if ((session.features.labels || session.features.dialog) &&
        !hooks.create(session, {little_draw_rva, reinterpret_cast<void*>(&label_draw_hook), reinterpret_cast<void**>(&original_label_draw)})) {
        session.features.labels = session.features.dialog = false;
    }
}

static void register_extension_label_hooks(Session& session, HookSet& hooks) {
    if (!session.features.labels) {
        return;
    }

    ModuleReference reference;

    if (!GetModuleHandleExW(0, L"samp.asi", &reference.module) || !file_hash_matches(reference.module, verified_extension_hash) ||
        !extension_label_sites_match(reference.module)) {
        return;
    }

    HMODULE pinned = nullptr;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(reference.module), &pinned)) {
        return;
    }

    const auto base = reinterpret_cast<UPtr>(pinned);
    const Size start = hooks.count;

    if (!hooks.create(
            session,
            {0,
                reinterpret_cast<void*>(&extension_label_project_hook),
                reinterpret_cast<void**>(&original_extension_label_project),
                reinterpret_cast<void*>(base + 0x44700)}) ||
        !hooks.create(
            session,
            {0,
                reinterpret_cast<void*>(&extension_label_font_hook),
                reinterpret_cast<void**>(&original_extension_label_font),
                reinterpret_cast<void*>(base + 0x231b0)})) {
        hooks.rollback(session, start);
        Logger::write(Logger::Level::warning, "Labels", "Client extension label hooks unavailable; original drawing retained.");
        return;
    }

    pinned_extension_module = pinned;
    session.extension_base = base;
    Logger::write(Logger::Level::info, "Labels", "Verified client extension (1.0.0.136) projected label hooks prepared.");
}

void register_chat_hooks(Session& session, HookSet& hooks) {
    if (!session.features.chat) {
        return;
    }

    const auto start = hooks.count;

    if (!hooks.create(session, {chat_add_rva, reinterpret_cast<void*>(&chat_add_hook), reinterpret_cast<void**>(&original_chat_add)}) ||
        !hooks.create(session, {chat_render_rva, reinterpret_cast<void*>(&chat_render_hook), reinterpret_cast<void**>(&original_chat_render)})) {
        hooks.rollback(session, start);
        session.features.chat = false;
    }

    if (session.features.chat && session.long_messages &&
        !hooks.create(session, {chat_message_rva, reinterpret_cast<void*>(&chat_message_hook), reinterpret_cast<void**>(&original_chat_message)})) {
        session.long_messages = false;
    }
}

static void register_window_hooks(Session& candidate, HookSet& hooks) {
    if (!candidate.features.input && !candidate.features.dialog) {
        return;
    }

    const Size start = hooks.count;
    const std::array bindings = {
        HookBinding{native_window_proc_rva, reinterpret_cast<void*>(&native_input_window_proc), reinterpret_cast<void**>(&original_native_window_proc)},
        HookBinding{input_refresh_rva, reinterpret_cast<void*>(&input_refresh_hook), reinterpret_cast<void**>(&original_input_refresh)},
        HookBinding{edit_render_rva, reinterpret_cast<void*>(&edit_render_hook), reinterpret_cast<void**>(&original_edit_render)},
        HookBinding{0, reinterpret_cast<void*>(&input_peek_message), reinterpret_cast<void**>(&original_peek_message), reinterpret_cast<void*>(&PeekMessageA)},
        HookBinding{
            0,
            reinterpret_cast<void*>(&input_dispatch_message),
            reinterpret_cast<void**>(&original_dispatch_message),
            reinterpret_cast<void*>(&DispatchMessageA)},
    };

    for (const auto& binding : bindings) {
        if (!hooks.create(candidate, binding)) {
            hooks.rollback(candidate, start);
            candidate.features.input = candidate.features.dialog = false;
            return;
        }
    }
}

void register_input_hooks(Session& candidate, HookSet& hooks) {
    if (!candidate.features.input) {
        return;
    }

    const Size start = hooks.count;
    const std::array bindings = {
        HookBinding{input_open_rva, reinterpret_cast<void*>(&input_open_hook), reinterpret_cast<void**>(&original_input_open)},
        HookBinding{input_close_rva, reinterpret_cast<void*>(&input_close_hook), reinterpret_cast<void**>(&original_input_close)},
        HookBinding{input_process_rva, reinterpret_cast<void*>(&input_process_hook), reinterpret_cast<void**>(&original_input_process)},
        HookBinding{input_recall_up_rva, reinterpret_cast<void*>(&input_recall_up_hook), reinterpret_cast<void**>(&original_recall_up)},
        HookBinding{input_recall_down_rva, reinterpret_cast<void*>(&input_recall_down_hook), reinterpret_cast<void**>(&original_recall_down)},
        HookBinding{edit_message_rva, reinterpret_cast<void*>(&edit_message_hook), reinterpret_cast<void**>(&original_edit_message)},
    };

    for (const auto& binding : bindings) {
        if (!hooks.create(candidate, binding)) {
            hooks.rollback(candidate, start);
            candidate.features.input = false;
            return;
        }
    }
}

static void register_dialog_hooks(Session& session, HookSet& hooks) {
    if (!session.features.dialog) {
        return;
    }

    const Size start = hooks.count;
    const std::array bindings = {
        HookBinding{0x6fa50, reinterpret_cast<void*>(&dialog_show_hook), reinterpret_cast<void**>(&original_dialog_show)},
        HookBinding{0x6f2a0, reinterpret_cast<void*>(&dialog_hide_hook), reinterpret_cast<void**>(&original_dialog_hide)},
        HookBinding{0x6f2d0, reinterpret_cast<void*>(&dialog_draw_hook), reinterpret_cast<void**>(&original_dialog_draw)},
        HookBinding{0x6ef40, reinterpret_cast<void*>(&dialog_recalc_hook), reinterpret_cast<void**>(&original_dialog_recalc)},
        HookBinding{0x700d0, reinterpret_cast<void*>(&dialog_close_hook), reinterpret_cast<void**>(&original_dialog_close)},
        HookBinding{0x6f120, reinterpret_cast<void*>(&dialog_width_hook), reinterpret_cast<void**>(&original_dialog_width)},
        HookBinding{0x73680, reinterpret_cast<void*>(&dialog_font_hook), reinterpret_cast<void**>(&original_font_draw)},
        HookBinding{0x850d0, reinterpret_cast<void*>(&dialog_edit_text_hook), reinterpret_cast<void**>(&original_edit_text)},
        HookBinding{0x8a440, reinterpret_cast<void*>(&dialog_list_item_hook), reinterpret_cast<void**>(&original_list_item)},
        HookBinding{0x90230, reinterpret_cast<void*>(&dialog_edit_render_hook), reinterpret_cast<void**>(&original_dialog_edit_render)},
    };

    for (const auto& binding : bindings) {
        if (!hooks.create(session, binding)) {
            hooks.rollback(session, start);
            session.features.dialog = false;
            return;
        }
    }
}

static void register_extension_dialog_hooks(Session& session, HookSet& hooks) {
    if (!session.features.dialog) {
        return;
    }

    ModuleReference reference;

    if (!GetModuleHandleExW(0, L"samp.asi", &reference.module) || !file_hash_matches(reference.module, verified_extension_hash) ||
        !extension_dialog_sites_match(reference.module)) {
        return;
    }

    HMODULE pinned = nullptr;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(reference.module), &pinned)) {
        return;
    }

    const auto address = reinterpret_cast<UPtr>(pinned) + 0x334f0;

    if (hooks.create(
            session,
            {0,
                reinterpret_cast<void*>(&extension_dialog_body_hook),
                reinterpret_cast<void**>(&original_extension_dialog_body),
                reinterpret_cast<void*>(address)})) {
        pinned_extension_module = pinned;
        Logger::write(Logger::Level::info, "Dialog", "Verified client extension (1.0.0.136) body hook prepared.");
    } else {
        Logger::write(Logger::Level::warning, "Dialog", "Client extension body hook unavailable; original drawing retained.");
    }
}

bool register_native_hooks(Session& session, HookSet& hooks) {
    if (!register_device_hooks(session, hooks)) {
        hooks.rollback(session, 0);
        return false;
    }

    register_label_hooks(session, hooks);
    register_extension_label_hooks(session, hooks);
    register_chat_hooks(session, hooks);
    register_window_hooks(session, hooks);
    register_input_hooks(session, hooks);
    register_dialog_hooks(session, hooks);
    register_extension_dialog_hooks(session, hooks);
    return true;
}

bool activate_native_hooks(Session& candidate, HMODULE client_module, const HookSet& hooks) {
    bool activation_succeeded = candidate.features.labels || candidate.features.chat || candidate.features.input || candidate.features.dialog;
    candidate.published = true;
    active_session = &candidate;
    HMODULE pinned = nullptr;

    if (activation_succeeded) {
        constexpr DWORD pin_flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN;

        if (!GetModuleHandleExW(pin_flags, reinterpret_cast<LPCWSTR>(&install), &pinned)) {
            const DWORD error_code = GetLastError();
            Logger::write_code(Logger::Level::error, "Hooks", "GetModuleHandleExW(PIN SAVi)", error_code);
            activation_succeeded = false;
        } else if (!GetModuleHandleExW(pin_flags, reinterpret_cast<LPCWSTR>(client_module), &pinned)) {
            const DWORD error_code = GetLastError();
            Logger::write_code(Logger::Level::error, "Hooks", "GetModuleHandleExW(PIN samp.dll)", error_code);
            activation_succeeded = false;
        }
    }

    if (activation_succeeded) {
        for (Size i = 0; i < hooks.count; ++i) {
            const auto& hook = hooks.entries[i];
            const auto status = MH_QueueEnableHook(hook_address(candidate, hook));

            if (!hook_call_succeeded(status, "MH_QueueEnableHook", hook.rva)) {
                activation_succeeded = false;
                break;
            }
        }
    }

    if (activation_succeeded) {
        activation_succeeded = hook_call_succeeded(MH_ApplyQueued(), "MH_ApplyQueued", 0);
    }

    if (!activation_succeeded) {
        for (Size i = 0; i < hooks.count; ++i) {
            MH_DisableHook(hook_address(candidate, hooks.entries[i]));
        }
    }

    return activation_succeeded;
}

// Verification, installation and activation

bool install(Session& session) noexcept {
    const auto& options = session.options;
    const auto initial_report = [](bool enabled) {
        return FeatureReport{
            enabled ? FeatureState::unsupported : FeatureState::disabled,
            enabled ? "GTA layout, DL-R1 profile or required sites unavailable" : "disabled by configuration"};
    };
    session.report = {
        initial_report(options.enabled && options.chat),
        initial_report(options.enabled && options.input),
        initial_report(options.enabled && options.labels),
        initial_report(options.enabled && options.dialog)};

    if (!options.enabled || (!options.labels && !options.chat && !options.input && !options.dialog)) {
        Logger::write(Logger::Level::info, "Config", "Unicode surfaces disabled by configuration.");
        return false;
    }

    try {
        ModuleReference reference;

        if (!GetModuleHandleExW(0, L"samp.dll", &reference.module)) {
            const DWORD error_code = GetLastError();
            Logger::write_code(Logger::Level::warning, "Client", "GetModuleHandleExW(samp.dll), plugin inactive", error_code);
            return false;
        }

        if (!is_compatible_game(GetModuleHandleW(nullptr)) || !is_compatible_dl_client(reference.module)) {
            Logger::write(Logger::Level::warning, "Client", "Host layout, profile or live code is incompatible, Unicode remains native.");
            return false;
        }

        auto* candidate = &session;
        candidate->features.labels = options.labels && label_sites_match(reference.module);
        candidate->features.chat = options.chat && chat_sites_match(reference.module);
        candidate->features.dialog = options.dialog && dialog_sites_match(reference.module);
        candidate->features.input = options.input;

        for (const auto& site : input_sites) {
            if (candidate->features.input && !matches_live_bytes(reference.module, site.rva, site.bytes)) {
                candidate->features.input = false;
            }
        }

        if (candidate->features.input) {
            const auto game = GetModuleHandleW(nullptr);
            void* peek = nullptr;
            void* dispatch = nullptr;
            candidate->features.input = matches_live_bytes(game, 0x348a57, ByteArray<6>{0xff, 0x15, 0xbc, 0x82, 0x85, 0x00}, "gta_sa.exe") &&
                matches_live_bytes(game, 0x348a7c, ByteArray<6>{0xff, 0x15, 0xc0, 0x82, 0x85, 0x00}, "gta_sa.exe") && read_native_field(game, 0x4582bc, peek) &&
                peek == reinterpret_cast<void*>(&PeekMessageA) && read_native_field(game, 0x4582c0, dispatch) &&
                dispatch == reinterpret_cast<void*>(&DispatchMessageA);
            // The callback's absolute netgame operand is relocated with samp.dll.
            ByteArray<8> default_bytes{0xa1, 0, 0, 0, 0, 0x85, 0xc0, 0x74};
            const auto netgame_address = reinterpret_cast<UPtr>(reference.module) + 0x2aca24;
            std::memcpy(default_bytes.data() + 1, &netgame_address, sizeof(netgame_address));
            candidate->features.input &= matches_live_bytes(reference.module, default_command_rva, default_bytes);
            ByteArray<8> window_bytes{0xa1, 0, 0, 0, 0, 0x83, 0xec, 0x10};
            const auto state_address = reinterpret_cast<UPtr>(reference.module) + 0x2aca60;
            std::memcpy(window_bytes.data() + 1, &state_address, sizeof(state_address));
            candidate->features.input &= matches_live_bytes(reference.module, native_window_proc_rva, window_bytes);
        }

        if (candidate->features.dialog) {
            const auto game = GetModuleHandleW(nullptr);
            void* peek = nullptr;
            void* dispatch = nullptr;
            ByteArray<8> window_bytes{0xa1, 0, 0, 0, 0, 0x83, 0xec, 0x10};
            const auto state_address = reinterpret_cast<UPtr>(reference.module) + 0x2aca60;
            std::memcpy(window_bytes.data() + 1, &state_address, sizeof(state_address));
            candidate->features.dialog = matches_live_bytes(reference.module, native_window_proc_rva, window_bytes) &&
                matches_live_bytes(reference.module, input_refresh_rva, ByteArray<8>{0x56, 0x8b, 0x35, 0x1c, 0x7c, 0xc9, 0x00, 0x85}) &&
                matches_live_bytes(game, 0x348a57, ByteArray<6>{0xff, 0x15, 0xbc, 0x82, 0x85, 0x00}, "gta_sa.exe") &&
                matches_live_bytes(game, 0x348a7c, ByteArray<6>{0xff, 0x15, 0xc0, 0x82, 0x85, 0x00}, "gta_sa.exe") && read_native_field(game, 0x4582bc, peek) &&
                peek == reinterpret_cast<void*>(&PeekMessageA) && read_native_field(game, 0x4582c0, dispatch) &&
                dispatch == reinterpret_cast<void*>(&DispatchMessageA);
        }

        candidate->long_messages = candidate->features.chat &&
            matches_live_bytes(reference.module, chat_message_rva, ByteArray<8>{0x56, 0x8b, 0x74, 0x24, 0x0c, 0x8b, 0xc6, 0x57}) &&
            matches_live_bytes(reference.module, chat_prepare_rva, ByteArray<8>{0x55, 0x8b, 0xec, 0x81, 0xec, 0x04, 0x08, 0x00}) &&
            matches_live_bytes(reference.module, 0x66e90, ByteArray<8>{0x8b, 0x44, 0x24, 0x04, 0x80, 0x38, 0x00, 0x74});

        if (!candidate->features.labels && !candidate->features.chat && !candidate->features.input && !candidate->features.dialog) {
            Logger::write(Logger::Level::warning, "Client", "No surface has verified live sites, original paths retained.");
            return false;
        }

        candidate->module_base = reinterpret_cast<UPtr>(reference.module);

        if (SAMP::GetBase() != candidate->module_base) {
            Logger::write(Logger::Level::warning, "Client", "SAMP-API module base differs from the verified DL-R1 image, hooks disabled.");
            return false;
        }

        const auto verified_report = [](bool enabled, FeatureReport& report) {
            if (enabled) {
                report = {FeatureState::failed, "hook installation unavailable"};
            }
        };
        verified_report(candidate->features.chat, session.report.chat);
        verified_report(candidate->features.input, session.report.input);
        verified_report(candidate->features.labels, session.report.labels);
        verified_report(candidate->features.dialog, session.report.dialog);
        const auto minhook_status = MH_Initialize();

        if (minhook_status != MH_OK && minhook_status != MH_ERROR_ALREADY_INITIALIZED) {
            hook_call_succeeded(minhook_status, "MH_Initialize", 0);
            return false;
        }

        HookSet hooks;

        if (!register_native_hooks(*candidate, hooks)) {
            Logger::write(Logger::Level::error, "Hooks", "Device hooks unavailable, original paths retained.");
            return false;
        }

        // Activation publishes runtime before enabling hooks. Keep it alive even
        // if activation fails, callbacks may already hold this published state.

        if (!activate_native_hooks(*candidate, reference.module, hooks)) {
            Logger::write(Logger::Level::error, "Hooks", "Hook installation failed, original paths retained.");
            return false;
        }

        candidate->hooks_are_active.store(true, std::memory_order_release);

        if (session.features.chat) {
            session.report.chat = {FeatureState::active, "verified DL-R1 hooks active"};
        }

        if (session.features.input) {
            session.report.input = {FeatureState::active, "verified DL-R1 hooks active"};
        }

        if (session.features.labels) {
            session.report.labels = {FeatureState::active, "verified DL-R1 hooks active"};
        }

        if (session.features.dialog) {
            session.report.dialog = {FeatureState::active, "verified DL-R1 dialog hooks active"};
        }

        Logger::write(Logger::Level::info, "Hooks", candidate->features.dialog ? "Verified DL-R1 dialog hooks active." : "Dialogs remain native.");
        Logger::write(Logger::Level::info, "Hooks", candidate->features.labels ? "Verified DL-R1 label hooks active." : "Labels remain native.");
        Logger::write(Logger::Level::info, "Hooks", candidate->features.chat ? "Verified DL-R1 chat hooks active." : "Chat remains native.");
        Logger::write(Logger::Level::info, "Hooks", candidate->features.input ? "Verified DL-R1 Unicode input hooks active." : "Input remains native.");
        return true;
    } catch (...) {
        Logger::write(Logger::Level::error, "Client", "Unicode initialization unavailable, original paths retained.");
        return false;
    }
}

} // namespace SAVi::Client

#if defined(SAVI_BUILD_TESTS)
namespace SAVi::Fixtures {
bool compatible_dl_client_for_fixture(HMODULE module) noexcept {
    return Client::is_compatible_dl_client(module);
}

bool game_layout_for_fixture(UPtr loaded_base, const IMAGE_NT_HEADERS32& nt) noexcept {
    return Client::game_layout_matches(loaded_base, nt);
}

Client::Session* exchange_input_session(Client::Session* session) noexcept {
    auto* previous = Client::active_session;
    Client::active_session = session;
    return previous;
}

bool verify_input_chain_for_fixture(HWND window, WNDPROC predecessor, WNDPROC native) noexcept {
    const auto saved = Client::original_native_window_proc;
    auto* target = reinterpret_cast<void*>(native);

    if (MH_CreateHook(target, reinterpret_cast<void*>(&Client::native_input_window_proc), reinterpret_cast<void**>(&Client::original_native_window_proc)) !=
        MH_OK) {
        return false;
    }

    const bool enabled = MH_EnableHook(target) == MH_OK;
    const bool verified = enabled && Client::probe_input_chain(window, predecessor);
    MH_RemoveHook(target);
    Client::original_native_window_proc = saved;
    return verified;
}
} // namespace SAVi::Fixtures
#endif
