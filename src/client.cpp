#include "client.hpp"
#include "unicode_chat.hpp"
#include "unicode_input.hpp"
#include "unicode_labels.hpp"
#include "logger.hpp"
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
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <limits>
#include <type_traits>

namespace SAVi::Client {
namespace {
template <class T>
bool read_native_field(const void* owner, std::uintptr_t offset, T& result) noexcept {
    if (!owner) {
        return false;
    }
    const auto owner_address = reinterpret_cast<std::uintptr_t>(owner);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - owner_address) {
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

template <std::size_t N>
bool copy_native_string(const char* source, std::array<char, N>& copy, std::string_view& result) noexcept {
    if (!source) {
        return false;
    }
    std::size_t copied_byte_count = 0;
    while (copied_byte_count < copy.size()) {
        const auto address = reinterpret_cast<std::uintptr_t>(source) + copied_byte_count;
        const auto read_byte_count = std::min(copy.size() - copied_byte_count, 4096u - (address & 4095u));
        SIZE_T bytes_read = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), copy.data() + copied_byte_count, read_byte_count, &bytes_read) ||
            bytes_read != read_byte_count) {
            return false;
        }
        if (const auto* terminator = static_cast<const char*>(std::memchr(copy.data() + copied_byte_count, 0, read_byte_count))) {
            result = {copy.data(), static_cast<std::size_t>(terminator - copy.data())};
            return true;
        }
        copied_byte_count += read_byte_count;
    }
    return false;
}

template <class T>
bool write_native_field(void* owner, std::uintptr_t offset, const T& value) noexcept {
    if (!owner) {
        return false;
    }
    SIZE_T written = 0;
    return WriteProcessMemory(GetCurrentProcess(), static_cast<unsigned char*>(owner) + offset, &value, sizeof(value), &written) && written == sizeof(value);
}

// Verified DL-R1 identity and live sites
inline constexpr DWORD dl_timestamp = 0x5a6a3130;
inline constexpr DWORD dl_image_size = 0x2be000;
inline constexpr DWORD dl_entry_rva = 0xfdb60;
inline constexpr std::uintptr_t chat_render_rva = 0x673b0;
inline constexpr std::uintptr_t label_draw_rva = 0x6b6d0;
inline constexpr std::uintptr_t chat_add_rva = 0x67650;
inline constexpr std::uintptr_t chat_entry_rva = 0x66ee0;
inline constexpr std::uintptr_t chat_direct_call_rva = 0x67927;
inline constexpr std::uintptr_t chat_cached_call_rva = 0x67a3d;
inline constexpr std::uintptr_t chat_direct_return_rva = 0x6792c;
inline constexpr std::uintptr_t chat_cached_return_rva = 0x67a42;
inline constexpr std::uintptr_t font_description_rva = 0x737c0;
inline constexpr std::uintptr_t font_metrics_rva = 0x737e0;
inline constexpr std::uintptr_t label_begin_rva = 0x6b6b0;
inline constexpr std::uintptr_t label_end_rva = 0x6b6c0;
inline constexpr std::uintptr_t label_font_call_rva = 0x6b821;
inline constexpr std::uintptr_t scrollbar_position_offset = 0x8e;
inline constexpr std::uintptr_t gta_screen_width_rva = 0x817044;
inline constexpr std::array<unsigned char, 14> chat_render_bytes = {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x83, 0xec, 0x70, 0x53, 0x55, 0x56, 0x8b, 0xf1};
inline constexpr std::array<unsigned char, 11> label_draw_bytes = {0x83, 0xec, 0x64, 0x53, 0x56, 0x57, 0x8b, 0xf9, 0x83, 0x3f, 0x00};

inline constexpr std::array<unsigned char, 16> fonts_lost_bytes = {
    0x56, 0x8b, 0xf1, 0x8b, 0x06, 0x8b, 0x08, 0x50, 0xff, 0x51, 0x40, 0x8b, 0x46, 0x04, 0x8b, 0x10};
inline constexpr std::array<unsigned char, 16> fonts_reset_bytes = {
    0x56, 0x8b, 0xf1, 0x8b, 0x06, 0x8b, 0x08, 0x50, 0xff, 0x51, 0x44, 0x8b, 0x46, 0x04, 0x8b, 0x10};
inline constexpr std::array<unsigned char, 16> font_description_bytes = {
    0x8b, 0x44, 0x24, 0x04, 0x8b, 0x40, 0x04, 0x8b, 0x08, 0x89, 0x44, 0x24, 0x04, 0xff, 0x61, 0x14};
inline constexpr std::array<unsigned char, 16> font_metrics_bytes = {
    0x8b, 0x44, 0x24, 0x04, 0x8b, 0x40, 0x04, 0x8b, 0x08, 0x89, 0x44, 0x24, 0x04, 0xff, 0x61, 0x1c};
inline constexpr std::array<unsigned char, 16> little_draw_bytes = {
    0x51, 0x56, 0x57, 0x8b, 0x7c, 0x24, 0x14, 0x85, 0xff, 0x8b, 0xf1, 0x0f, 0x84, 0x56, 0x01, 0x00};
inline constexpr std::array<unsigned char, 16> label_begin_bytes = {
    0x8b, 0x41, 0x04, 0x85, 0xc0, 0x74, 0x08, 0x8b, 0x08, 0x6a, 0x10, 0x50, 0xff, 0x51, 0x20, 0xc3};
inline constexpr std::array<unsigned char, 14> label_end_bytes = {0x8b, 0x41, 0x04, 0x85, 0xc0, 0x74, 0x06, 0x8b, 0x08, 0x50, 0xff, 0x51, 0x2c, 0xc3};
inline constexpr std::array<unsigned char, 5> label_font_call_bytes = {0xe8, 0xfa, 0xf6, 0xff, 0xff};
inline constexpr std::array<unsigned char, 16> chat_add_bytes = {
    0x55, 0x56, 0x8b, 0xe9, 0x57, 0x8d, 0xbd, 0x32, 0x01, 0x00, 0x00, 0x8d, 0xb5, 0x2e, 0x02, 0x00};
inline constexpr std::array<unsigned char, 15> chat_entry_bytes = {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x81, 0xec, 0x0c, 0x02, 0x00, 0x00, 0x53, 0x8b, 0xd9};
inline constexpr std::array<unsigned char, 5> chat_direct_call_bytes = {0xe8, 0x84, 0xfa, 0xff, 0xff};
inline constexpr std::array<unsigned char, 5> chat_cached_call_bytes = {0xe8, 0x6e, 0xf9, 0xff, 0xff};

inline constexpr std::uintptr_t input_open_rva = 0x68ec0;
inline constexpr std::uintptr_t input_close_rva = 0x68fc0;
inline constexpr std::uintptr_t input_process_rva = 0x69410;
inline constexpr std::uintptr_t input_recall_up_rva = 0x69070;
inline constexpr std::uintptr_t input_recall_down_rva = 0x690e0;
inline constexpr std::uintptr_t input_refresh_rva = 0x61940;
inline constexpr std::uintptr_t edit_message_rva = 0x88da0;
inline constexpr std::uintptr_t edit_render_rva = 0x8ee80;
inline constexpr std::uintptr_t edit_set_wide_rva = 0x9b9a0;
inline constexpr std::uintptr_t chat_message_rva = 0x67be0;
inline constexpr std::uintptr_t chat_prepare_rva = 0xb5c40;
inline constexpr std::uintptr_t default_command_rva = 0x67f50;
inline constexpr std::uintptr_t native_window_proc_rva = 0x610d0;
inline constexpr std::uintptr_t audio_window_proc_rva = 0x69f00;
inline constexpr std::uintptr_t audio_previous_proc_rva = 0x65ca20;
inline constexpr std::uintptr_t edit_buffer_offset = 0x4d;
inline constexpr std::uintptr_t edit_caret_offset = 0x119;
inline constexpr std::uintptr_t edit_anchor_offset = 0x11e;

struct NativeSite {
    std::uintptr_t rva;
    std::array<unsigned char, 8> bytes;
};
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

inline constexpr std::uintptr_t little_draw_rva = 0x6af20;
inline constexpr std::uintptr_t fonts_lost_rva = 0x6abc0;
inline constexpr std::uintptr_t fonts_reset_rva = 0x6ac00;
inline constexpr std::uintptr_t label_font_return_rva = 0x6b826;
// ScrCreate3DTextLabel passes 2048 to DecodeString (local RVA 0xf709)
// Its NUL-terminated output is copied into native pool-owned storage

bool common_sites_match(HMODULE module) noexcept;
bool label_sites_match(HMODULE module) noexcept;
bool chat_sites_match(HMODULE module) noexcept;
bool is_verified_dl_client(HMODULE module) noexcept;
template <std::size_t N>
bool matches_live_bytes(HMODULE module, std::uintptr_t rva, const std::array<unsigned char, N>& bytes) noexcept {
    std::array<unsigned char, N> actual{};
    const bool site_is_verified = read_native_field(module, rva, actual) && actual == bytes;
    if (!site_is_verified) {
        std::array<char, 192> diagnostic{};
        std::snprintf(
            diagnostic.data(), diagnostic.size(), "Live bytes unreadable or changed at samp.dll+0x%08lx, site rejected.", static_cast<unsigned long>(rva));
        Logger::write(Logger::Level::warning, "Client", diagnostic.data());
    }
    return site_is_verified;
}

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

template <class Function>
Function vtable_method(void* object, std::size_t slot) noexcept {
    return reinterpret_cast<Function>((*static_cast<void***>(object))[slot]);
}

bool read_font_metrics(const Session& session, void* font, FontDesc& description, TEXTMETRICW& metrics) noexcept;

Session* active_session = nullptr;
} // namespace

struct HookBinding {
    std::uintptr_t rva;
    void* replacement;
    void** original;
    void* target = nullptr;
};
struct HookSet {
    std::array<HookBinding, 19> entries{};
    std::size_t count = 0;
    bool create(Session& session, HookBinding hook);
    void rollback(Session& session, std::size_t start) noexcept;
};
static bool register_native_hooks(Session& session, HookSet& hooks);
static bool activate_native_hooks(Session& session, HMODULE module, const HookSet& hooks);
static bool register_device_hooks(Session& session, HookSet& hooks);
static void register_chat_hooks(Session& session, HookSet& hooks);
static void register_input_hooks(Session& session, HookSet& hooks);
static void register_label_hooks(Session& session, HookSet& hooks);
static bool hook_call_succeeded(int status, const char* operation, std::uintptr_t rva) noexcept;

// Client observation and identity
namespace {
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

} // namespace

Observation observe_loaded_client() noexcept {
    ModuleReference reference;
    if (!GetModuleHandleExW(0, L"samp.dll", &reference.module)) {
        return {};
    }
    Observation result{ObservationState::unknown};
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS32 nt{};
    if (!read_native_field(reference.module, 0, dos)) {
        return result;
    }
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < static_cast<LONG>(sizeof(dos)) || dos.e_lfanew > 0x100000) {
        return result;
    }
    if (!read_native_field(reference.module, static_cast<std::uintptr_t>(dos.e_lfanew), nt)) {
        return result;
    }
    if (nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386 || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        return result;
    }
    result.timestamp = nt.FileHeader.TimeDateStamp;
    result.image_size = nt.OptionalHeader.SizeOfImage;
    if (result.timestamp != dl_timestamp || result.image_size != dl_image_size || nt.OptionalHeader.AddressOfEntryPoint != dl_entry_rva) {
        return result;
    }

    std::array<unsigned char, chat_render_bytes.size()> chat{};
    std::array<unsigned char, label_draw_bytes.size()> label{};
    result.chat_bytes_match = read_native_field(reference.module, chat_render_rva, chat) && chat == chat_render_bytes;
    result.label_bytes_match = read_native_field(reference.module, label_draw_rva, label) && label == label_draw_bytes;
    result.state = ObservationState::dl_candidate;
    return result;
}

namespace {
struct FileHashResources {
    FileHashResources() noexcept = default;
    FileHashResources(const FileHashResources&) = delete;
    FileHashResources& operator=(const FileHashResources&) = delete;

    HANDLE file = INVALID_HANDLE_VALUE;
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;

    // BCrypt borrows this storage until the hash handle is destroyed
    std::array<UCHAR, 1024> hash_object{};

    ~FileHashResources() noexcept {
        if (hash) {
            BCryptDestroyHash(hash);
        }
        if (algorithm) {
            BCryptCloseAlgorithmProvider(algorithm, 0);
        }
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
        }
    }
};

bool file_hash_matches(HMODULE module, const char* expected_hex_digest) noexcept {
    std::array<wchar_t, 32768> path{};
    const DWORD path_length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!path_length || path_length >= path.size()) {
        return false;
    }
    FileHashResources resources;
    resources.file = CreateFileW(path.data(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (resources.file == INVALID_HANDLE_VALUE) {
        return false;
    }
    std::array<UCHAR, 32> digest{};
    DWORD object_size = 0, property_bytes_read = 0;
    if (BCryptOpenAlgorithmProvider(&resources.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
        return false;
    }
    if (BCryptGetProperty(resources.algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&object_size), sizeof(object_size), &property_bytes_read, 0) <
        0) {
        return false;
    }
    if (object_size > resources.hash_object.size()) {
        return false;
    }
    if (BCryptCreateHash(resources.algorithm, &resources.hash, resources.hash_object.data(), object_size, nullptr, 0, 0) < 0) {
        return false;
    }

    std::array<UCHAR, 32768> buffer{};
    for (;;) {
        DWORD bytes_read = 0;
        if (!ReadFile(resources.file, buffer.data(), static_cast<DWORD>(buffer.size()), &bytes_read, nullptr)) {
            return false;
        }
        if (!bytes_read) {
            break;
        }
        if (BCryptHashData(resources.hash, buffer.data(), bytes_read, 0) < 0) {
            return false;
        }
    }
    if (BCryptFinishHash(resources.hash, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0) {
        return false;
    }

    constexpr char hex[] = "0123456789abcdef";
    std::array<char, 65> actual_hex_digest{};
    for (std::size_t byte_index = 0; byte_index < digest.size(); ++byte_index) {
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

bool is_verified_dl_client(HMODULE module) noexcept {
    if (observe_loaded_client().state != ObservationState::dl_candidate) {
        Logger::write(Logger::Level::warning, "Client", "Loaded SA-MP image is not the supported DL-R1 candidate.");
        return false;
    }
    if (GetModuleHandleW(L"omp-client.dll")) {
        Logger::write(Logger::Level::warning, "Client", "omp-client.dll is loaded, this configuration remains native.");
        return false;
    }
    if (!file_hash_matches(nullptr, "f01a00ce950fa40ca1ed59df0e789848c6edcf6405456274965885d0929343ac")) {
        Logger::write(Logger::Level::warning, "Client", "GTA executable identity could not be verified, hooks disabled.");
        return false;
    }
    if (!file_hash_matches(module, "10d12316c2977ab6f9041b615003b6d2f2adeed0a414045493b9f2b8d3b12880")) {
        Logger::write(Logger::Level::warning, "Client", "samp.dll identity could not be verified, hooks disabled.");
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
    if (reinterpret_cast<std::uintptr_t>(vtable_method<FontGetDescription>(font, 5)) != client_runtime.module_base + font_description_rva ||
        reinterpret_cast<std::uintptr_t>(vtable_method<FontGetMetrics>(font, 7)) != client_runtime.module_base + font_metrics_rva) {
        font_notice.write(Logger::Level::warning, "Client", "Native font dispatch differs from verified DL-R1 wrappers, font access rejected.");
        return false;
    }
    const HRESULT description_result = vtable_method<FontGetDescription>(font, 5)(font, &font_description);
    if (FAILED(description_result)) {
        font_notice.write_code(Logger::Level::warning, "Client", "Native font GetDescription", static_cast<std::uint32_t>(description_result));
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
        sprite_notice.write_code(Logger::Level::warning, "Client", "Native sprite GetDevice", static_cast<std::uint32_t>(device_result));
        return false;
    }
    const HRESULT transform_result = vtable_method<SpriteGetTransform>(sprite, 4)(sprite, &transform);
    if (FAILED(transform_result)) {
        sprite_notice.write_code(Logger::Level::warning, "Client", "Native sprite GetTransform", static_cast<std::uint32_t>(transform_result));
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

// Chat Window integration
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

template <class T>
static T row_value(const ChatRow& row, std::size_t offset) noexcept {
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
std::int32_t ChatRow::timestamp() const noexcept {
    return row_value<std::int32_t>(*this, offsetof(NativeChatRow, m_timestamp));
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
    result = {row.prefix(), static_cast<std::size_t>(end - row.prefix())};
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
    result = {text, static_cast<std::size_t>(end - text)};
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
    style.max_width = 505;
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
using NativeChatAdd = void(__thiscall*)(SAMP::CChat*, int, const char*, const char*, DWORD, DWORD);
using NativeChatRender = void(__thiscall*)(SAMP::CChat*);
using NativeChatMessage = void(__thiscall*)(SAMP::CChat*, DWORD, const char*);
static NativeChatAdd original_chat_add = nullptr;
static NativeChatRender original_chat_render = nullptr;
static NativeChatMessage original_chat_message = nullptr;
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
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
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

// Chat Input integration
using NativeInputAction = void(__thiscall*)(SAMP::CInput*);
static_assert(offsetof(SAMP::CInput, m_pEditbox) == 8 && offsetof(SAMP::CInput, m_bEnabled) == 0x14e0);
static_assert(sizeof(SAMP::CInput::m_szInput) == 129 && sizeof(SAMP::CInput::m_szRecallBufffer) == 1290);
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
using NativePeekMessage = BOOL(WINAPI*)(LPMSG, HWND, UINT, UINT, UINT);
using NativeDispatchMessage = LRESULT(WINAPI*)(const MSG*);
static NativePeekMessage original_peek_message = nullptr;
static NativeDispatchMessage original_dispatch_message = nullptr;
static LRESULT CALLBACK input_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;
static WNDPROC original_native_window_proc = nullptr;

struct InputChainProbe {
    HWND window;
    unsigned visits = 0;
};

static thread_local InputChainProbe* active_input_probe = nullptr;
static constexpr WPARAM input_probe_marker = 0x53415649;
static HMODULE pinned_audio_module = nullptr;

static LRESULT CALLBACK native_input_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    if (active_input_probe && active_input_probe->window == window && message == WM_NULL && wparam == input_probe_marker && lparam == 0) 
    {
        if (active_input_probe->visits++ != 0) 
        {
            return 0;
        }
    }
    return original_native_window_proc(window, message, wparam, lparam);
}

static bool probe_input_chain(HWND window, WNDPROC predecessor) noexcept {
    InputChainProbe probe{window};
    struct ProbeScope {
        InputChainProbe* previous = active_input_probe;
        explicit ProbeScope(InputChainProbe& probe) noexcept {
            active_input_probe = &probe;
        }
        ~ProbeScope() noexcept {
            active_input_probe = previous;
        }
    } scope(probe);
    try {
        CallWindowProcW(predecessor, window, WM_NULL, input_probe_marker, 0);
        return probe.visits == 1;
    } catch (...) {
        return false;
    }
}

static bool audio_sites_match(HMODULE module) noexcept {
    const auto base = reinterpret_cast<std::uintptr_t>(module);
    std::array<unsigned char, 24> entry{0x6a, 0xff, 0x68, 0, 0, 0, 0, 0x64, 0xa1, 0, 0, 0, 0, 0x50, 0x81, 0xec, 0xe4, 0x03, 0, 0, 0x53, 0x55, 0x56, 0x57};
    const auto handler = base + 0xdc1d8;
    std::memcpy(entry.data() + 3, &handler, sizeof(handler));
    std::array<unsigned char, 30> forwarding{
        0x8b, 0xac, 0x24, 0x10, 0x04, 0, 0, 0x8b, 0x84, 0x24, 0x08, 0x04, 0, 0, 0x8b, 0x0d, 0, 0, 0, 0, 0x57, 0x55, 0x53, 0x50, 0x51, 0xe9, 0x3a, 0x17, 0, 0};
    const auto previous = base + audio_previous_proc_rva;
    std::memcpy(forwarding.data() + 16, &previous, sizeof(previous));
    return matches_live_bytes(module, audio_window_proc_rva, entry) && matches_live_bytes(module, 0x69f5b, forwarding) &&
        matches_live_bytes(module, 0x6b6b3, std::array<unsigned char, 6>{0xe8, 0xa2, 0xfa, 0x64, 0, 0xc3}) &&
        matches_live_bytes(module, 0x6b6d2, std::array<unsigned char, 3>{0xc2, 0x10, 0});
}

static bool audio_chain_unchanged(const InputBinding& binding) noexcept {
    WNDPROC current = nullptr;
    return binding.chain_module == pinned_audio_module && binding.downstream && read_native_field(binding.chain_module, audio_previous_proc_rva, current) &&
        current == binding.downstream;
}

static bool verify_audio_chain(HWND window, WNDPROC predecessor, HMODULE& module, WNDPROC& downstream) noexcept {
    ModuleReference reference;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(predecessor), &reference.module) ||
        reinterpret_cast<std::uintptr_t>(predecessor) != reinterpret_cast<std::uintptr_t>(reference.module) + audio_window_proc_rva) {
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
    const auto& input = active_session->input_binding;
    const auto game = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (input.thread_id.load(std::memory_order_acquire) == GetCurrentThreadId() && input.window && input.previous &&
        reinterpret_cast<std::uintptr_t>(_ReturnAddress()) == game + 0x348a5d) {
        return PeekMessageW(message, window, first, last, flags);
    }
    return original_peek_message(message, window, first, last, flags);
}

static LRESULT WINAPI input_dispatch_message(const MSG* message) noexcept {
    const auto& input = active_session->input_binding;
    const auto game = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (input.thread_id.load(std::memory_order_acquire) == GetCurrentThreadId() && input.window && input.previous &&
        reinterpret_cast<std::uintptr_t>(_ReturnAddress()) == game + 0x348a82) {
        // Match the W retrieval above. Windows translates for other ANSI windows
        return DispatchMessageW(message);
    }
    return original_dispatch_message(message);
}

static LRESULT CALLBACK input_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    auto& session = *active_session;
    auto& binding = session.input_binding;
    const bool changed_chain = binding.chain_module && !audio_chain_unchanged(binding);
    const auto previous = changed_chain ? binding.downstream : binding.previous;
    if (changed_chain && session.input && message != WM_NCDESTROY) 
    {
        session.input->chain_error();
    }

    LRESULT result = 0;
    // Destruction must reach the predecessor and release the binding even if a
    // feature would otherwise consume this message. Snapshot before reentrancy.
    if (message != WM_NCDESTROY && session.input && session.input->message(window, message, wparam, lparam, result)) 
    {
        return result;
    }
    result = previous ? CallWindowProcW(previous, window, message, wparam, lparam) : DefWindowProcW(window, message, wparam, lparam);
    if (message == WM_NCDESTROY) {
        if (session.input) {
            session.input->destroyed();
        }
        binding.window = nullptr;
        binding.previous = nullptr;
        binding.restore = nullptr;
        binding.restore_unicode = false;
        binding.chain_module = nullptr;
        binding.downstream = nullptr;
        binding.edit = nullptr;
        binding.owner = nullptr;
        binding.thread_id.store(0, std::memory_order_release);
    }
    return result;
}
bool owns_input_window(const InputBinding& binding) noexcept {
    return binding.window && reinterpret_cast<WNDPROC>(GetWindowLongPtrW(binding.window, GWLP_WNDPROC)) == &input_window_proc &&
        (!binding.chain_module || audio_chain_unchanged(binding));
}
bool input_enabled(void* owner) noexcept {
    BOOL enabled = FALSE;
    return owner && read_native_field(owner, offsetof(SAMP::CInput, m_bEnabled), enabled) && enabled;
}
bool read_input_edit(void* owner, void*& edit) noexcept {
    return read_native_field(owner, offsetof(SAMP::CInput, m_pEditbox), edit);
}
bool InputAttachResult::ready() const noexcept {
    return state == InputAttachState::attached || state == InputAttachState::already_attached;
}

const char* InputAttachResult::reason() const noexcept {
    switch (state) 
    {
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
    D3DDEVICE_CREATION_PARAMETERS parameters{};

    if (!read_native_field(input.owner, offsetof(SAMP::CInput, m_pDevice), device) || !device) 
    {
        return {};
    }

    const auto result = device->GetCreationParameters(&parameters);
    if (FAILED(result)) 
    {
        return {InputAttachState::unavailable, static_cast<DWORD>(result)};
    }

    const auto window = parameters.hFocusWindow;
    const auto native = reinterpret_cast<WNDPROC>(session.module_base + native_window_proc_rva);
    auto attachment = attach_input_window(input, window, native);

    if (attachment.state != InputAttachState::unexpected_procedure) 
    {
        return attachment;
    }

    const auto predecessor = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window, GWLP_WNDPROC));
    HMODULE module = nullptr;
    WNDPROC downstream = nullptr;

    if (!verify_audio_chain(window, predecessor, module, downstream)) 
    {
        return {InputAttachState::unverified_chain};
    }

    attachment = attach_input_window(input, window, predecessor);

    if (attachment.ready()) 
    {
        input.chain_module = module;
        input.downstream = downstream;
        Logger::write(Logger::Level::info, "Input", "Verified audio.dll predecessor, live forwarding reaches the identified DL-R1 window procedure.");
    }
    return attachment;
}

InputAttachResult attach_input_window(InputBinding& input, HWND window, WNDPROC expected) noexcept {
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
    if (!ansi || !wide) 
    {
        return {InputAttachState::win32_failure, !ansi ? ansi_error : wide_error};
    }

    // A/W getters can return opaque call-procedure handles. Only a direct match
    // proves the expected native predecessor, never dereference or invoke a
    // cookie directly. CallWindowProcW handles the exact saved predecessor
    if (!expected || expected == &input_window_proc || (ansi != reinterpret_cast<LONG_PTR>(expected) && wide != reinterpret_cast<LONG_PTR>(expected))) 
    {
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
    return {InputAttachState::attached};
}

bool rollback_input_window(InputBinding& input) noexcept {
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
    if (!restored) 
    {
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
bool project_input(const Session& session, InputBinding& binding, const std::wstring& text, std::size_t caret, std::size_t anchor) noexcept {
    const auto set_wide = reinterpret_cast<NativeSetWide>(session.module_base + edit_set_wide_rva);
    const int caret_index = static_cast<int>(caret), anchor_index = static_cast<int>(anchor), first_visible = 0;
    return set_wide(static_cast<unsigned char*>(binding.edit) + edit_buffer_offset, text.c_str()) &&
        write_native_field(binding.edit, edit_caret_offset, caret_index) && write_native_field(binding.edit, edit_anchor_offset, anchor_index) &&
        write_native_field(binding.edit, 0x122, first_visible);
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
                reinterpret_cast<std::uintptr_t>(handler) != session.module_base + default_command_rva)) {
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
    auto& input = session.input_binding;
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
    if (edit == session.input_binding.edit && session.input && session.input->message(session.input_binding.window, message, wparam, lparam, result)) {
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
void register_input_hooks(Session& candidate, HookSet& hooks) {
    if (!candidate.features.input) {
        return;
    }
    const auto input_start = hooks.count;
    const std::array input_hooks = {
        HookBinding{native_window_proc_rva, reinterpret_cast<void*>(&native_input_window_proc), reinterpret_cast<void**>(&original_native_window_proc)},
        HookBinding{input_open_rva, reinterpret_cast<void*>(&input_open_hook), reinterpret_cast<void**>(&original_input_open)},
        HookBinding{input_close_rva, reinterpret_cast<void*>(&input_close_hook), reinterpret_cast<void**>(&original_input_close)},
        HookBinding{input_process_rva, reinterpret_cast<void*>(&input_process_hook), reinterpret_cast<void**>(&original_input_process)},
        HookBinding{input_recall_up_rva, reinterpret_cast<void*>(&input_recall_up_hook), reinterpret_cast<void**>(&original_recall_up)},
        HookBinding{input_recall_down_rva, reinterpret_cast<void*>(&input_recall_down_hook), reinterpret_cast<void**>(&original_recall_down)},
        HookBinding{input_refresh_rva, reinterpret_cast<void*>(&input_refresh_hook), reinterpret_cast<void**>(&original_input_refresh)},
        HookBinding{edit_message_rva, reinterpret_cast<void*>(&edit_message_hook), reinterpret_cast<void**>(&original_edit_message)},
        HookBinding{edit_render_rva, reinterpret_cast<void*>(&edit_render_hook), reinterpret_cast<void**>(&original_edit_render)},
        HookBinding{0, reinterpret_cast<void*>(&input_peek_message), reinterpret_cast<void**>(&original_peek_message), reinterpret_cast<void*>(&PeekMessageA)},
        HookBinding{
            0,
            reinterpret_cast<void*>(&input_dispatch_message),
            reinterpret_cast<void**>(&original_dispatch_message),
            reinterpret_cast<void*>(&DispatchMessageA)},
    };
    for (const auto& hook : input_hooks) {
        if (!hooks.create(candidate, hook)) {
            hooks.rollback(candidate, input_start);
            candidate.features.input = false;
            break;
        }
    }
}

// 3D Label integration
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

bool copy_label_text(const char* text, std::array<char, label_byte_limit + 1>& storage, std::string_view& bytes) noexcept {
    return copy_native_string(text, storage, bytes);
}
using NativeLabelDraw = void(__thiscall*)(SAMP::CFonts*, ID3DXSprite*, const char*, RECT, int, DWORD, BOOL);
static NativeLabelDraw original_label_draw = nullptr;
static void __fastcall label_draw_hook(
    SAMP::CFonts* fonts, void*, ID3DXSprite* sprite, const char* text, RECT rect, int flags, DWORD color, BOOL shadow) noexcept {
    auto& session = *active_session;
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    if (session.hooks_are_active.load(std::memory_order_acquire) && session.features.labels && sprite && flags == 0x101 &&
        caller == session.module_base + label_font_return_rva && session.labels && session.labels->draw({fonts, sprite, text, rect, color, shadow})) {
        return;
    }
    original_label_draw(fonts, sprite, text, rect, flags, color, shadow);
}
void register_label_hooks(Session& session, HookSet& hooks) {
    if (session.features.labels &&
        !hooks.create(session, {little_draw_rva, reinterpret_cast<void*>(&label_draw_hook), reinterpret_cast<void**>(&original_label_draw)})) {
        session.features.labels = false;
    }
}

// Hook lifecycle and device events
bool hook_call_succeeded(int status, const char* operation, std::uintptr_t rva) noexcept {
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
    Logger::write_code(Logger::Level::error, "Hooks", diagnostic.data(), static_cast<std::uint32_t>(status));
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
void HookSet::rollback(Session& session, std::size_t start) noexcept {
    while (count > start) {
        MH_RemoveHook(hook_address(session, entries[--count]));
    }
}
using NativeDeviceEvent = void(__thiscall*)(SAMP::CFonts*);
static NativeDeviceEvent original_fonts_lost = nullptr, original_fonts_reset = nullptr;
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
bool register_device_hooks(Session& session, HookSet& hooks) {
    return hooks.create(session, {fonts_lost_rva, reinterpret_cast<void*>(&fonts_lost_hook), reinterpret_cast<void**>(&original_fonts_lost)}) &&
        hooks.create(session, {fonts_reset_rva, reinterpret_cast<void*>(&fonts_reset_hook), reinterpret_cast<void**>(&original_fonts_reset)});
}
bool register_native_hooks(Session& session, HookSet& hooks) {
    if (!register_device_hooks(session, hooks)) {
        hooks.rollback(session, 0);
        return false;
    }
    register_label_hooks(session, hooks);
    register_chat_hooks(session, hooks);
    register_input_hooks(session, hooks);
    return true;
}
bool activate_native_hooks(Session& candidate, HMODULE client_module, const HookSet& hooks) {
    bool activation_succeeded = candidate.features.labels || candidate.features.chat || candidate.features.input;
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
        for (std::size_t i = 0; i < hooks.count; ++i) {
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
        for (std::size_t i = 0; i < hooks.count; ++i) {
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
            enabled ? "DL-R1 identity or required sites unavailable" : "disabled by configuration"};
    };
    session.report = {
        initial_report(options.enabled && options.chat), initial_report(options.enabled && options.input), initial_report(options.enabled && options.labels)};
    if (!options.enabled || (!options.labels && !options.chat && !options.input)) {
        Logger::write(Logger::Level::info, "Config", "Unicode surfaces disabled by configuration.");
        return false;
    }

    try {
        ModuleReference reference;
        if (!GetModuleHandleExW(0, L"samp.dll", &reference.module)) {
            const DWORD error_code = GetLastError();
            Logger::write_code(Logger::Level::warning, "Client", "GetModuleHandleExW(samp.dll), addon inactive", error_code);
            return false;
        }
        if (!is_verified_dl_client(reference.module)) {
            Logger::write(Logger::Level::warning, "Client", "Profile or live code not verified, Unicode remains native.");
            return false;
        }

        auto* candidate = &session;
        candidate->features.labels = options.labels && label_sites_match(reference.module);
        candidate->features.chat = options.chat && chat_sites_match(reference.module);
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
            candidate->features.input = matches_live_bytes(game, 0x348a57, std::array<unsigned char, 6>{0xff, 0x15, 0xbc, 0x82, 0x85, 0x00}) &&
                matches_live_bytes(game, 0x348a7c, std::array<unsigned char, 6>{0xff, 0x15, 0xc0, 0x82, 0x85, 0x00}) &&
                read_native_field(game, 0x4582bc, peek) && peek == reinterpret_cast<void*>(&PeekMessageA) && read_native_field(game, 0x4582c0, dispatch) &&
                dispatch == reinterpret_cast<void*>(&DispatchMessageA);
            // The callback's absolute netgame operand is relocated with samp.dll.
            std::array<unsigned char, 8> default_bytes{0xa1, 0, 0, 0, 0, 0x85, 0xc0, 0x74};
            const auto netgame_address = reinterpret_cast<std::uintptr_t>(reference.module) + 0x2aca24;
            std::memcpy(default_bytes.data() + 1, &netgame_address, sizeof(netgame_address));
            candidate->features.input &= matches_live_bytes(reference.module, default_command_rva, default_bytes);
            std::array<unsigned char, 8> window_bytes{0xa1, 0, 0, 0, 0, 0x83, 0xec, 0x10};
            const auto state_address = reinterpret_cast<std::uintptr_t>(reference.module) + 0x2aca60;
            std::memcpy(window_bytes.data() + 1, &state_address, sizeof(state_address));
            candidate->features.input &= matches_live_bytes(reference.module, native_window_proc_rva, window_bytes);
        }
        candidate->long_messages = candidate->features.chat &&
            matches_live_bytes(reference.module, chat_message_rva, std::array<unsigned char, 8>{0x56, 0x8b, 0x74, 0x24, 0x0c, 0x8b, 0xc6, 0x57}) &&
            matches_live_bytes(reference.module, chat_prepare_rva, std::array<unsigned char, 8>{0x55, 0x8b, 0xec, 0x81, 0xec, 0x04, 0x08, 0x00}) &&
            matches_live_bytes(reference.module, 0x66e90, std::array<unsigned char, 8>{0x8b, 0x44, 0x24, 0x04, 0x80, 0x38, 0x00, 0x74});
        if (!candidate->features.labels && !candidate->features.chat && !candidate->features.input) {
            Logger::write(Logger::Level::warning, "Client", "No surface has verified live sites, original paths retained.");
            return false;
        }
        candidate->module_base = reinterpret_cast<std::uintptr_t>(reference.module);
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
