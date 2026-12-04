#include "client.hpp"
#include "logger.hpp"
#include "renderer.hpp"
#include "samp/CChat.h"

#include <windows.h>
#include <bcrypt.h>
#include <intrin.h>
#include <MinHook.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <ctime>
#include <deque>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace SAVi::Client {
namespace {

constexpr DWORD dl_timestamp = 0x5a6a3130;
constexpr DWORD dl_image_size = 0x2be000;
constexpr DWORD dl_entry_rva = 0xfdb60;
constexpr std::uintptr_t chat_render_rva = 0x673b0;
constexpr std::uintptr_t label_draw_rva = 0x6b6d0;
constexpr std::uintptr_t chat_add_rva = 0x67650;
constexpr std::uintptr_t chat_entry_rva = 0x66ee0;
constexpr std::uintptr_t chat_direct_call_rva = 0x67927;
constexpr std::uintptr_t chat_cached_call_rva = 0x67a3d;
constexpr std::uintptr_t chat_direct_return_rva = 0x6792c;
constexpr std::uintptr_t chat_cached_return_rva = 0x67a42;
constexpr std::uintptr_t font_description_rva = 0x737c0;
constexpr std::uintptr_t font_metrics_rva = 0x737e0;
constexpr std::uintptr_t label_begin_rva = 0x6b6b0;
constexpr std::uintptr_t label_end_rva = 0x6b6c0;
constexpr std::uintptr_t label_font_call_rva = 0x6b821;
constexpr std::uintptr_t scrollbar_position_offset = 0x8e;
constexpr std::uintptr_t gta_screen_width_rva = 0x817044;
constexpr std::array<unsigned char, 14> chat_render_bytes = {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x83, 0xec, 0x70, 0x53, 0x55, 0x56, 0x8b, 0xf1};
constexpr std::array<unsigned char, 11> label_draw_bytes = {0x83, 0xec, 0x64, 0x53, 0x56, 0x57, 0x8b, 0xf9, 0x83, 0x3f, 0x00};

constexpr std::array<unsigned char, 16> fonts_lost_bytes = {0x56, 0x8b, 0xf1, 0x8b, 0x06, 0x8b, 0x08, 0x50, 0xff, 0x51, 0x40, 0x8b, 0x46, 0x04, 0x8b, 0x10};
constexpr std::array<unsigned char, 16> fonts_reset_bytes = {0x56, 0x8b, 0xf1, 0x8b, 0x06, 0x8b, 0x08, 0x50, 0xff, 0x51, 0x44, 0x8b, 0x46, 0x04, 0x8b, 0x10};
constexpr std::array<unsigned char, 16> font_description_bytes = {
    0x8b, 0x44, 0x24, 0x04, 0x8b, 0x40, 0x04, 0x8b, 0x08, 0x89, 0x44, 0x24, 0x04, 0xff, 0x61, 0x14};
constexpr std::array<unsigned char, 16> font_metrics_bytes = {0x8b, 0x44, 0x24, 0x04, 0x8b, 0x40, 0x04, 0x8b, 0x08, 0x89, 0x44, 0x24, 0x04, 0xff, 0x61, 0x1c};
constexpr std::array<unsigned char, 16> little_draw_bytes = {0x51, 0x56, 0x57, 0x8b, 0x7c, 0x24, 0x14, 0x85, 0xff, 0x8b, 0xf1, 0x0f, 0x84, 0x56, 0x01, 0x00};
constexpr std::array<unsigned char, 16> label_begin_bytes = {0x8b, 0x41, 0x04, 0x85, 0xc0, 0x74, 0x08, 0x8b, 0x08, 0x6a, 0x10, 0x50, 0xff, 0x51, 0x20, 0xc3};
constexpr std::array<unsigned char, 14> label_end_bytes = {0x8b, 0x41, 0x04, 0x85, 0xc0, 0x74, 0x06, 0x8b, 0x08, 0x50, 0xff, 0x51, 0x2c, 0xc3};
constexpr std::array<unsigned char, 5> label_font_call_bytes = {0xe8, 0xfa, 0xf6, 0xff, 0xff};
constexpr std::array<unsigned char, 16> chat_add_bytes = {0x55, 0x56, 0x8b, 0xe9, 0x57, 0x8d, 0xbd, 0x32, 0x01, 0x00, 0x00, 0x8d, 0xb5, 0x2e, 0x02, 0x00};
constexpr std::array<unsigned char, 15> chat_entry_bytes = {0x55, 0x8b, 0xec, 0x83, 0xe4, 0xf8, 0x81, 0xec, 0x0c, 0x02, 0x00, 0x00, 0x53, 0x8b, 0xd9};
constexpr std::array<unsigned char, 5> chat_direct_call_bytes = {0xe8, 0x84, 0xfa, 0xff, 0xff};
constexpr std::array<unsigned char, 5> chat_cached_call_bytes = {0xe8, 0x6e, 0xf9, 0xff, 0xff};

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
constexpr std::uintptr_t little_draw_rva = 0x6af20;
constexpr std::uintptr_t fonts_lost_rva = 0x6abc0;
constexpr std::uintptr_t fonts_reset_rva = 0x6ac00;
constexpr std::uintptr_t label_font_return_rva = 0x6b826;
// ScrCreate3DTextLabel passes 2048 to DecodeString (local RVA 0xf709)
// Its NUL-terminated output is copied into native pool-owned storage
constexpr std::size_t label_byte_limit = 2047;

// Native layouts, trampolines and runtime ownership

using NativeLabelDraw = void(__thiscall*)(SAMP::CFonts*, ID3DXSprite*, const char*, RECT, int, DWORD, BOOL);
using NativeDeviceEvent = void(__thiscall*)(SAMP::CFonts*);
using NativeChatRender = void(__thiscall*)(SAMP::CChat*);
NativeLabelDraw original_label_draw = nullptr;
NativeDeviceEvent original_fonts_lost = nullptr;
NativeDeviceEvent original_fonts_reset = nullptr;
using NativeChatAdd = void(__thiscall*)(SAMP::CChat*, int, const char*, const char*, DWORD, DWORD);
NativeChatAdd original_chat_add = nullptr;
NativeChatRender original_chat_render = nullptr;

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
constexpr std::size_t native_chat_row_limit = SAMP::CChat::MAX_MESSAGES;
constexpr std::size_t chat_text_byte_limit = sizeof(NativeChatRow::m_szText);
constexpr std::size_t chat_prefix_byte_limit = 24;
constexpr std::size_t native_chat_split_byte = 72;
constexpr std::size_t native_split_space_tolerance = 12;

using NativeChatHistory = std::array<NativeChatRow, native_chat_row_limit>;
static_assert(sizeof(NativeChatHistory) == sizeof(SAMP::CChat::m_entry));

bool chat_rows_match(const NativeChatRow& left, const NativeChatRow& right) noexcept {
    return std::memcmp(&left, &right, sizeof(NativeChatRow)) == 0;
}

bool chat_history_matches(const NativeChatHistory& left, const NativeChatHistory& right) noexcept {
    return std::equal(left.begin(), left.end(), right.begin(), chat_rows_match);
}

const char* chat_row_text(const NativeChatRow& row) noexcept {
    return reinterpret_cast<const char*>(&row) + offsetof(NativeChatRow, m_szText);
}

bool view_chat_row_text(const NativeChatRow& row, std::string_view& result) noexcept {
    const auto* text = chat_row_text(row);
    const auto* end = static_cast<const char*>(std::memchr(text, 0, chat_text_byte_limit + 1));
    if (!end) {
        return false;
    }
    result = {text, static_cast<std::size_t>(end - text)};
    return true;
}

struct CapturedChatMessage {
    std::vector<NativeChatRow> native_rows;
    std::optional<Unicode::StyledText> logical_text;
    NativeChatRow first_row_header{};
    std::optional<Unicode::TextStyle> cached_wrap_style;
    std::vector<Unicode::StyledText> wrapped_lines;
    bool cached_timestamps_enabled = false;
};

struct ChatHistory {
    SAMP::CChat* native_owner = nullptr;
    NativeChatHistory native_snapshot{};
    std::deque<CapturedChatMessage> captured_messages;
    std::size_t native_row_count = 0;
    std::uint64_t generation = 0;
};

struct ClientDiagnostics {
    Logger::OnceNotice label_draw;
    Logger::OnceNotice invalid_label;
    Logger::OnceNotice invalid_chat;
    Logger::OnceNotice chat_draw;
    Logger::OnceNotice history_reset;
    Logger::OnceNotice label_input;
    Logger::OnceNotice label_font;
    Logger::OnceNotice label_submit;
    Logger::OnceNotice chat_capture;
    Logger::OnceNotice chat_association;
    Logger::OnceNotice chat_viewport;
    Logger::OnceNotice chat_preparation;
    Logger::OnceNotice chat_exception;
    Logger::OnceNotice label_exception;
    Logger::OnceNotice render_thread;
    Logger::OnceNotice chat_window_write;
};

struct ClientRuntime {
    Options options;
    std::uintptr_t module_base = 0;
    Unicode::Renderer renderer;
    std::atomic<DWORD> render_thread_id{0};
    std::atomic_bool device_is_lost{false};
    std::atomic_bool hooks_are_active{false};
    ClientDiagnostics diagnostics;
    bool chat_submission_failed = false;
    ChatHistory chat_history;
};

ClientRuntime* runtime = nullptr;

// Native memory and render access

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

bool read_font_metrics(const ClientRuntime& client_runtime, void* font, FontDesc& font_description, TEXTMETRICW& font_metrics) noexcept {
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

bool claim_or_check_render_thread(ClientRuntime& state) noexcept;

bool try_draw_unicode_label(SAMP::CFonts* fonts, ID3DXSprite* sprite, const char* native_text, RECT label_rect, DWORD text_color, BOOL draw_shadow) {
    auto& client_runtime = *runtime;

    if (client_runtime.device_is_lost.load(std::memory_order_acquire) || !claim_or_check_render_thread(client_runtime)) {
        return false;
    }
    std::array<char, label_byte_limit + 1> text_copy{};
    std::string_view text_bytes;
    if (!copy_native_string(native_text, text_copy, text_bytes)) {
        client_runtime.diagnostics.label_input.write(
            Logger::Level::warning,
            "Labels",
            "Label input unreadable or unterminated within its verified bound, native text "
            "retained.");
        return false;
    }

    if (std::none_of(text_bytes.begin(), text_bytes.end(), [](unsigned char c) {
            return c >= 0x80;
        })) {
        return false;
    }
    const auto decoded = Unicode::decode_text(text_bytes, text_color, label_byte_limit);
    if (decoded.status != Unicode::TextStatus::ready) {
        client_runtime.diagnostics.invalid_label.write(
            Logger::Level::warning, "Labels", "Unsupported label bytes, using native text (further notices suppressed).");
        return false;
    }
    if (!client_runtime.renderer.initialize()) {
        return false;
    }

    SAMP::CFont* font = nullptr;
    if (!read_native_field(fonts, offsetof(SAMP::CFonts, m_pLittleFont), font)) {
        return false;
    }
    FontDesc font_description{};
    TEXTMETRICW font_metrics{};
    if (!read_font_metrics(client_runtime, font, font_description, font_metrics)) {
        client_runtime.diagnostics.label_font.write(
            Logger::Level::warning, "Labels", "Native label font dispatch or metrics unavailable, native text retained.");
        return false;
    }
    const LONG em_height_px = font_metrics.tmHeight - font_metrics.tmInternalLeading;
    if (em_height_px <= 0 || em_height_px > 128) {
        client_runtime.diagnostics.label_font.write(
            Logger::Level::warning, "Labels", "Native label font height outside the verified range, native text retained.");
        return false;
    }
    Unicode::TextStyle style;
    style.font_family = font_description.face;
    style.locale = client_runtime.options.locale;
    style.font_size = static_cast<float>(em_height_px);
    style.font_weight = font_description.weight;
    style.italic = font_description.italic != FALSE;
    style.max_width = 2048;
    style.max_height = 2048;
    style.centered = true;
    style.outline = draw_shadow != FALSE;
    style.shadow_offset = draw_shadow ? 1.0f : 0.0f;
    Microsoft::WRL::ComPtr<IDirect3DDevice9> device;
    if (!read_screen_sprite_device(sprite, device)) {
        return false;
    }

    const auto uploaded = client_runtime.renderer.upload(decoded.value, style, device.Get());
    if (!uploaded.texture) {
        return false;
    }
    const Vector3 sprite_position{
        (label_rect.left + label_rect.right) * 0.5f - style.max_width * 0.5f + uploaded.prepared->origin_x,
        static_cast<float>(label_rect.top) + uploaded.prepared->origin_y,
        0};
    const auto draw_sprite = vtable_method<SpriteDraw>(sprite, 9);
    const HRESULT submitted = draw_sprite(sprite, uploaded.texture, nullptr, nullptr, &sprite_position, 0xffffffff);
    if (FAILED(submitted)) {
        client_runtime.diagnostics.label_submit.write_code(
            Logger::Level::error, "Labels", "Native sprite label submission failed, native text retained", static_cast<std::uint32_t>(submitted));
    }
    return SUCCEEDED(submitted);
}

bool claim_or_check_render_thread(ClientRuntime& client_runtime) noexcept {
    DWORD unclaimed_thread_id = 0;
    client_runtime.render_thread_id.compare_exchange_strong(unclaimed_thread_id, GetCurrentThreadId());
    const bool is_render_thread = client_runtime.render_thread_id.load() == GetCurrentThreadId();
    if (!is_render_thread) {
        client_runtime.diagnostics.render_thread.write(
            Logger::Level::warning, "Client", "Callback is outside the claimed render thread, native path retained.");
    }
    return is_render_thread;
}

void reset_chat_history(SAMP::CChat* native_owner, const NativeChatHistory& native_snapshot) {
    auto& history = runtime->chat_history;
    history.native_owner = native_owner;
    history.native_snapshot = native_snapshot;
    history.captured_messages.clear();
    history.native_row_count = native_snapshot.size();
    ++history.generation;
    for (const auto& row : native_snapshot) {
        history.captured_messages.push_back({{row}, {}});
    }
}

void append_captured_message(ChatHistory& history, CapturedChatMessage message, const NativeChatHistory& after) {
    history.native_row_count += message.native_rows.size();
    history.captured_messages.push_back(std::move(message));
    while (history.native_row_count > after.size()) {
        auto& oldest = history.captured_messages.front();
        oldest.native_rows.erase(oldest.native_rows.begin());

        --history.native_row_count;
        if (oldest.native_rows.empty()) {
            history.captured_messages.pop_front();
        }
    }
    history.native_snapshot = after;
}

template <std::size_t N>
bool view_native_string(const char (&text)[N], std::string_view& result) noexcept {
    const auto* end = static_cast<const char*>(std::memchr(text, 0, N));
    if (!end) {
        return false;
    }
    result = {text, static_cast<std::size_t>(end - text)};
    return true;
}

struct ChatInsertionMetadata {
    int entry_type;
    DWORD text_color;
    DWORD prefix_color;
    bool has_prefix;
    std::size_t native_row_count;
};

bool matches_native_chat_insertion(
    const NativeChatHistory& native_before,
    const NativeChatHistory& native_after,
    const ChatInsertionMetadata& insertion,
    std::string_view text_bytes,
    std::string_view prefix_bytes) {

    bool insertion_matches = true;
    for (std::size_t i = 0; i < native_after.size() - insertion.native_row_count; ++i) {
        insertion_matches &= chat_rows_match(native_after[i], native_before[i + insertion.native_row_count]);
    }
    for (std::size_t i = native_after.size() - insertion.native_row_count; i < native_after.size(); ++i) {
        insertion_matches &= native_after[i].m_nType == insertion.entry_type && native_after[i].m_textColor == insertion.text_color &&
            native_after[i].m_prefixColor == insertion.prefix_color;
    }
    std::string_view first_text_bytes, last_text_bytes;
    const auto& first_inserted_row = native_after[native_after.size() - insertion.native_row_count];
    const auto& last_inserted_row = native_after.back();
    insertion_matches &= view_chat_row_text(first_inserted_row, first_text_bytes) && view_chat_row_text(last_inserted_row, last_text_bytes);
    if (insertion.native_row_count == 1) {
        insertion_matches &= first_text_bytes == text_bytes;
    } else {
        std::size_t split_byte_index = native_chat_split_byte;
        while (split_byte_index && text_bytes[split_byte_index] != ' ') {
            --split_byte_index;
        }
        const bool uses_hard_split = native_chat_split_byte - split_byte_index > native_split_space_tolerance;
        if (uses_hard_split) {
            split_byte_index = native_chat_split_byte;
        }
        insertion_matches &= first_text_bytes == text_bytes.substr(0, split_byte_index) &&
            last_text_bytes == text_bytes.substr(split_byte_index + (uses_hard_split ? 0 : 1)) && last_inserted_row.m_szPrefix[0] == 0;
    }
    std::string_view stored_prefix;
    insertion_matches &=
        view_native_string(first_inserted_row.m_szPrefix, stored_prefix) && stored_prefix == (insertion.has_prefix ? std::string(prefix_bytes) + ":" : "");
    return insertion_matches;
}

bool is_supported_chat_entry(int entry_type) noexcept {
    return entry_type == 2 || entry_type == 4 || entry_type == 8;
}

struct ChatCapture {
    ChatInsertionMetadata insertion;
    NativeChatHistory before{};
    std::array<char, chat_text_byte_limit + 1> text_copy{};
    std::array<char, chat_prefix_byte_limit + 1> prefix_copy{};
    std::string_view text_bytes;
    std::string_view prefix_bytes;
    std::optional<Unicode::StyledText> logical_text;
};

bool capture_chat_input(SAMP::CChat* native_chat, const char* input_text, const char* input_prefix, ChatCapture& capture) noexcept {
    const bool snapshot_read = read_native_field(native_chat, offsetof(SAMP::CChat, m_entry), capture.before);
    try {
        const bool prefix_read = !input_prefix || copy_native_string(input_prefix, capture.prefix_copy, capture.prefix_bytes);
        if (!snapshot_read || !prefix_read) {
            return false;
        }
        if (!is_supported_chat_entry(capture.insertion.entry_type)) {
            return false;
        }
        if (!copy_native_string(input_text, capture.text_copy, capture.text_bytes)) {
            return false;
        }

        capture.insertion.native_row_count = capture.insertion.entry_type == 2 && capture.text_bytes.size() > native_chat_split_byte ? 2 : 1;
        auto decoded_text = Unicode::decode_text(capture.text_bytes, capture.insertion.text_color | 0xff000000, chat_text_byte_limit);
        const auto decoded_prefix = Unicode::decode_text(capture.prefix_bytes, capture.insertion.prefix_color | 0xff000000, chat_prefix_byte_limit);
        if (decoded_text.status != Unicode::TextStatus::ready || decoded_prefix.status != Unicode::TextStatus::ready) {
            runtime->diagnostics.invalid_chat.write(Logger::Level::warning, "Chat", "Unsupported chat bytes, using native text (further notices suppressed).");
            return true;
        }
        if (decoded_text.value.has_non_ascii || decoded_prefix.value.has_non_ascii) {
            capture.logical_text = std::move(decoded_text.value);
        }
        return true;
    } catch (...) {
        runtime->diagnostics.chat_capture.write(Logger::Level::error, "Chat", "Exception during pre-insertion capture, native insertion continues.");
        return false;
    }
}

void __fastcall chat_add_hook(
    SAMP::CChat* native_chat, void*, int entry_type, const char* input_text, const char* input_prefix, DWORD text_color, DWORD prefix_color) noexcept {
    ChatCapture capture{{entry_type, text_color, prefix_color, input_prefix != nullptr, 1}};
    bool capture_is_valid = false;
    if (runtime->hooks_are_active.load(std::memory_order_acquire) && claim_or_check_render_thread(*runtime)) {
        capture_is_valid = capture_chat_input(native_chat, input_text, input_prefix, capture);
    }

    original_chat_add(native_chat, entry_type, input_text, input_prefix, text_color, prefix_color);
    if (!capture_is_valid) {
        return;
    }

    try {
        NativeChatHistory native_after{};
        if (!read_native_field(native_chat, offsetof(SAMP::CChat, m_entry), native_after)) {
            return;
        }
        auto& history = runtime->chat_history;
        if (history.native_owner != native_chat || !chat_history_matches(history.native_snapshot, capture.before)) {
            reset_chat_history(native_chat, capture.before);
        }
        if (!matches_native_chat_insertion(capture.before, native_after, capture.insertion, capture.text_bytes, capture.prefix_bytes)) {
            runtime->diagnostics.chat_association.write(
                Logger::Level::warning,
                "Chat",
                "Native insertion differs from the verified split/history contract, associations "
                "reset.");
            reset_chat_history(native_chat, native_after);
            return;
        }

        CapturedChatMessage message;
        message.native_rows.assign(native_after.end() - capture.insertion.native_row_count, native_after.end());
        message.first_row_header = message.native_rows.front();
        message.logical_text = std::move(capture.logical_text);
        append_captured_message(history, std::move(message), native_after);
    } catch (...) {
        runtime->diagnostics.chat_capture.write(Logger::Level::error, "Chat", "Exception while associating native chat rows, associations invalidated.");
        runtime->chat_history.native_owner = nullptr;
    }
}

std::string format_chat_timestamp(const NativeChatRow& row, bool timestamps_enabled) {
    if (!timestamps_enabled || (row.m_nType == 2 && row.m_szPrefix[0] == 0)) {
        return {};
    }
    const __time32_t unix_timestamp = row.m_timestamp;
    tm local_time{};
    if (_localtime32_s(&local_time, &unix_timestamp) != 0) {
        return {};
    }
    char timestamp_text[16]{};
    return std::strftime(timestamp_text, sizeof(timestamp_text), "[%H:%M:%S]", &local_time) ? timestamp_text : "";
}

void append_styled_text(Unicode::StyledText& destination, const Unicode::StyledText& source) {
    const auto start = static_cast<std::uint32_t>(destination.text.size());
    destination.text += source.text;
    for (const auto& span : source.colors) {
        destination.colors.push_back({start + span.start, span.length, span.argb});
    }
    destination.has_non_ascii |= source.has_non_ascii;
}

Unicode::StyledText slice_styled_text(const Unicode::StyledText& text, std::uint32_t start, std::uint32_t end) {
    Unicode::StyledText result;
    result.text = text.text.substr(start, end - start);
    result.has_non_ascii = text.has_non_ascii;
    for (const auto& color : text.colors) {
        const auto first = std::max(start, color.start);
        const auto last = std::min(end, color.start + color.length);
        if (first < last) {
            result.colors.push_back({first - start, last - first, color.argb});
        }
    }
    return result;
}

struct VisualChatRow {
    NativeChatRow native_row{};
    std::optional<Unicode::StyledText> unicode_text;
};

enum class ChatDrawResult {
    use_native_draw,
    suppress_native_draw
};

struct ChatViewport {
    DWORD visible_row_count = 0;
    int mode = 0;
    bool timestamps_enabled = false;
    SAMP::CFonts* fonts = nullptr;
    ID3DXSprite* sprite = nullptr;
    int line_height_px = 0;
    int timestamp_width_px = 0;
    int first_visible_row = 0;
};

struct PreparedChatRow {
    VisualChatRow* visual_row;
    std::string timestamp_text;
    int prefix_width_px = 0;
    Unicode::Renderer::UploadedText uploaded_text;
    Microsoft::WRL::ComPtr<IDirect3DTexture9> retained_texture;
};

bool read_chat_viewport(SAMP::CChat* native_chat, ChatViewport& viewport) noexcept {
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

bool read_chat_text_style(SAMP::CFonts* fonts, int chat_mode, Unicode::TextStyle& style) {
    SAMP::CFont* font = nullptr;
    if (!read_native_field(fonts, offsetof(SAMP::CFonts, m_pFont), font)) {
        return false;
    }
    FontDesc font_description{};
    TEXTMETRICW font_metrics{};
    if (!read_font_metrics(*runtime, font, font_description, font_metrics)) {
        return false;
    }
    const LONG em_height_px = font_metrics.tmHeight - font_metrics.tmInternalLeading;
    if (em_height_px <= 0 || em_height_px > 128 || font_metrics.tmAscent <= 0 || font_metrics.tmAscent > font_metrics.tmHeight) {
        return false;
    }
    style.font_family = font_description.face;
    style.locale = runtime->options.locale;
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

std::optional<Unicode::StyledText> compose_chat_message(const CapturedChatMessage& message, bool timestamps_enabled) {
    const auto& first_row = message.first_row_header;
    std::string_view prefix_bytes;
    if (!view_native_string(first_row.m_szPrefix, prefix_bytes)) {
        return {};
    }
    const auto decoded_prefix = Unicode::decode_text(prefix_bytes, first_row.m_prefixColor | 0xff000000, 27);
    if (decoded_prefix.status != Unicode::TextStatus::ready) {
        return {};
    }

    Unicode::StyledText combined_text;
    const auto timestamp_text = format_chat_timestamp(first_row, timestamps_enabled);
    if (!timestamp_text.empty()) {
        append_styled_text(combined_text, Unicode::decode_text(timestamp_text + " ", first_row.m_textColor | 0xff000000, 64).value);
    }
    if (!prefix_bytes.empty()) {
        append_styled_text(combined_text, decoded_prefix.value);
        append_styled_text(combined_text, Unicode::decode_text(" ", first_row.m_textColor | 0xff000000, 1).value);
    }
    append_styled_text(combined_text, *message.logical_text);
    return combined_text;
}

std::deque<VisualChatRow> build_visual_chat_rows(bool timestamps_enabled, Unicode::TextStyle style) {
    std::deque<VisualChatRow> visual_rows;
    auto append_visual_row = [&](VisualChatRow row) {
        visual_rows.push_back(std::move(row));
        if (visual_rows.size() > native_chat_row_limit) {
            visual_rows.pop_front();
        }
    };
    style.wrap = true;
    for (auto& message : runtime->chat_history.captured_messages) {
        if (!message.logical_text) {
            for (const auto& row : message.native_rows) {
                append_visual_row({row, {}});
            }
            continue;
        }
        if (message.cached_wrap_style == style && message.cached_timestamps_enabled == timestamps_enabled) {
            for (const auto& line : message.wrapped_lines) {
                append_visual_row({{}, line});
            }
            continue;
        }
        const auto combined_text = compose_chat_message(message, timestamps_enabled);
        if (!combined_text) {
            return {};
        }
        const auto prepared_layout = runtime->renderer.prepare(*combined_text, style);
        if (!prepared_layout) {
            return {};
        }
        message.cached_wrap_style.reset();
        message.wrapped_lines.clear();
        std::uint32_t line_start = 0;
        for (const auto line_end : prepared_layout->line_ends) {
            auto visible_line_end = line_end;
            while (visible_line_end > line_start && combined_text->text[visible_line_end - 1] == L' ') {
                --visible_line_end;
            }
            auto line = slice_styled_text(*combined_text, line_start, visible_line_end);
            message.wrapped_lines.push_back(line);
            append_visual_row({{}, std::move(line)});
            line_start = line_end;
        }
        message.cached_wrap_style = style;
        message.cached_timestamps_enabled = timestamps_enabled;
    }
    while (visual_rows.size() < native_chat_row_limit) {
        visual_rows.push_front({});
    }
    return visual_rows;
}

bool prepare_native_chat_row(const ChatViewport& viewport, const NativeChatRow& native_row, PreparedChatRow& prepared_row) {
    using FontMeasureText = INT(WINAPI*)(void*, void*, const char*, INT, RECT*, DWORD, DWORD);
    std::string_view prefix_bytes, text_bytes;
    if (!view_native_string(native_row.m_szPrefix, prefix_bytes) || !view_chat_row_text(native_row, text_bytes)) {
        return false;
    }
    prepared_row.timestamp_text = format_chat_timestamp(native_row, viewport.timestamps_enabled);
    if (prefix_bytes.empty()) {
        return true;
    }

    RECT measured_prefix{};
    SAMP::CFont* font = nullptr;
    if (!read_native_field(viewport.fonts, offsetof(SAMP::CFonts, m_pFont), font) || !font) {
        return false;
    }
    if (!vtable_method<FontMeasureText>(font, 14)(font, nullptr, native_row.m_szPrefix, -1, &measured_prefix, DT_CALCRECT, 0xff000000)) {
        return false;
    }
    prepared_row.prefix_width_px = measured_prefix.right - measured_prefix.left;
    return true;
}

bool prepare_visible_chat_rows(
    ClientRuntime& client_runtime,
    const ChatViewport& viewport,
    std::deque<VisualChatRow>& visual_rows,
    const Unicode::TextStyle& style,
    IDirect3DDevice9* device,
    std::vector<PreparedChatRow>& prepared_rows) {
    prepared_rows.reserve(viewport.visible_row_count);
    std::size_t retained_texture_bytes = 0;
    for (DWORD visible_index = 0; visible_index < viewport.visible_row_count; ++visible_index) {
        auto& visual_row = visual_rows[viewport.first_visible_row + visible_index];
        PreparedChatRow prepared_row{&visual_row};
        if (visual_row.unicode_text && !visual_row.unicode_text->text.empty()) {
            prepared_row.uploaded_text = client_runtime.renderer.upload(*visual_row.unicode_text, style, device);
            if (!prepared_row.uploaded_text.texture) {
                return false;
            }
            retained_texture_bytes += prepared_row.uploaded_text.prepared->pixels.size();
            if (retained_texture_bytes > Unicode::Renderer::cache_byte_limit) {
                return false;
            }
            prepared_row.retained_texture = prepared_row.uploaded_text.texture;
        } else if (!visual_row.unicode_text && is_supported_chat_entry(visual_row.native_row.m_nType)) {
            if (!prepare_native_chat_row(viewport, visual_row.native_row, prepared_row)) {
                return false;
            }
        }
        prepared_rows.push_back(std::move(prepared_row));
    }
    return true;
}

ChatDrawResult submit_visible_chat_rows(
    SAMP::CChat* native_chat, ClientRuntime& client_runtime, const ChatViewport& viewport, std::vector<PreparedChatRow>& prepared_rows) {
    for (std::size_t visible_index = 0; visible_index < prepared_rows.size(); ++visible_index) {
        auto& prepared_row = prepared_rows[visible_index];
        const LONG row_top_px = 10 + static_cast<LONG>(visible_index) * (viewport.line_height_px + 1);
        SAMP::CRect row_rect(45, row_top_px, 550, visible_index == 0 ? 110 : row_top_px + viewport.line_height_px + 1);
        if (prepared_row.uploaded_text.texture) {
            const Vector3 sprite_position{
                45.0f + prepared_row.uploaded_text.prepared->origin_x, static_cast<float>(row_top_px) + prepared_row.uploaded_text.prepared->origin_y, 0};
            const auto draw_sprite = vtable_method<SpriteDraw>(viewport.sprite, 9);
            const HRESULT submitted = draw_sprite(viewport.sprite, prepared_row.uploaded_text.texture, nullptr, nullptr, &sprite_position, 0xffffffff);
            if (FAILED(submitted)) {
                if (!client_runtime.chat_submission_failed) {
                    client_runtime.chat_submission_failed = true;
                    Logger::write_code(
                        Logger::Level::error, "Chat", "Chat sprite submission failed, awaiting native redraw/reset", static_cast<std::uint32_t>(submitted));
                }
                return ChatDrawResult::suppress_native_draw;
            }
            continue;
        }
        if (prepared_row.visual_row->unicode_text) {
            continue;
        }

        const auto& native_row = prepared_row.visual_row->native_row;
        if (!is_supported_chat_entry(native_row.m_nType)) {
            continue;
        }
        if (!prepared_row.timestamp_text.empty()) {
            native_chat->RenderEntry(prepared_row.timestamp_text.c_str(), row_rect, native_row.m_textColor);
            row_rect.left = viewport.timestamp_width_px + 50;
        }
        if (native_row.m_nType == 2 && native_row.m_szPrefix[0]) {
            native_chat->RenderEntry(native_row.m_szPrefix, row_rect, native_row.m_prefixColor);
            row_rect.left += prepared_row.prefix_width_px + 5;
        }
        native_chat->RenderEntry(chat_row_text(native_row), row_rect, native_row.m_textColor);
    }

    if (client_runtime.chat_submission_failed) {
        client_runtime.chat_submission_failed = false;
        Logger::write(Logger::Level::info, "Chat", "Chat sprite submission recovered.");
    }

    const LONG window_bottom_px = 10 + static_cast<LONG>(viewport.visible_row_count + 1) * (viewport.line_height_px + 1);
    SIZE_T bytes_written = 0;
    const BOOL position_written = WriteProcessMemory(
        GetCurrentProcess(),
        reinterpret_cast<char*>(native_chat) + offsetof(SAMP::CChat, m_nWindowBottom),
        &window_bottom_px,
        sizeof(window_bottom_px),
        &bytes_written);
    if (!position_written) {
        const DWORD error_code = GetLastError();
        client_runtime.diagnostics.chat_window_write.write_code(Logger::Level::warning, "Chat", "WriteProcessMemory(chat window bottom)", error_code);
    } else if (bytes_written != sizeof(window_bottom_px)) {
        client_runtime.diagnostics.chat_window_write.write(Logger::Level::warning, "Chat", "Chat window bottom write was incomplete.");
    }
    client_runtime.diagnostics.chat_draw.write(Logger::Level::info, "Chat", "Captured Unicode chat rendered in native pass, 100 visual-row history.");
    return ChatDrawResult::suppress_native_draw;
}

ChatDrawResult try_render_unicode_chat(SAMP::CChat* native_chat) {
    auto& client_runtime = *runtime;

    if (client_runtime.device_is_lost.load(std::memory_order_acquire) || !claim_or_check_render_thread(client_runtime)) {
        return ChatDrawResult::use_native_draw;
    }
    NativeChatHistory native_snapshot{};
    if (!read_native_field(native_chat, offsetof(SAMP::CChat, m_entry), native_snapshot)) {
        return ChatDrawResult::use_native_draw;
    }
    if (client_runtime.chat_history.native_owner != native_chat || !chat_history_matches(client_runtime.chat_history.native_snapshot, native_snapshot)) {
        reset_chat_history(native_chat, native_snapshot);
        client_runtime.diagnostics.history_reset.write(Logger::Level::info, "Chat", "Chat history generation changed, old associations discarded.");
        return ChatDrawResult::use_native_draw;
    }
    if (std::none_of(
            client_runtime.chat_history.captured_messages.begin(), client_runtime.chat_history.captured_messages.end(), [](const CapturedChatMessage& message) {
                return message.logical_text.has_value();
            })) {
        return ChatDrawResult::use_native_draw;
    }

    ChatViewport viewport;
    if (!read_chat_viewport(native_chat, viewport)) {
        return ChatDrawResult::use_native_draw;
    }
    if (!client_runtime.renderer.initialize()) {
        return ChatDrawResult::use_native_draw;
    }

    Unicode::TextStyle style;
    if (!read_chat_text_style(viewport.fonts, viewport.mode, style)) {
        client_runtime.diagnostics.chat_viewport.write(Logger::Level::warning, "Chat", "Native font/style contract unavailable, native pass retained.");
        return ChatDrawResult::use_native_draw;
    }
    auto visual_rows = build_visual_chat_rows(viewport.timestamps_enabled != 0, style);
    if (visual_rows.size() != native_chat_row_limit) {
        return ChatDrawResult::use_native_draw;
    }
    style.wrap = false;

    Microsoft::WRL::ComPtr<IDirect3DDevice9> device;
    if (!read_screen_sprite_device(viewport.sprite, device)) {
        return ChatDrawResult::use_native_draw;
    }
    std::vector<PreparedChatRow> prepared_rows;
    if (!prepare_visible_chat_rows(client_runtime, viewport, visual_rows, style, device.Get(), prepared_rows)) {
        client_runtime.diagnostics.chat_preparation.write(
            Logger::Level::warning, "Chat", "Visible row preparation failed before submission, complete native pass retained.");
        return ChatDrawResult::use_native_draw;
    }

    return submit_visible_chat_rows(native_chat, client_runtime, viewport, prepared_rows);
}

void __fastcall chat_render_hook(SAMP::CChat* native_chat, void*) noexcept {
    const auto caller_address = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    if (runtime->hooks_are_active.load(std::memory_order_acquire) && runtime->options.chat &&
        (caller_address == runtime->module_base + chat_cached_return_rva || caller_address == runtime->module_base + chat_direct_return_rva)) {
        try {
            if (try_render_unicode_chat(native_chat) == ChatDrawResult::suppress_native_draw) {
                return;
            }
        } catch (...) {
            runtime->diagnostics.chat_exception.write(Logger::Level::error, "Chat", "Exception in Unicode chat callback, native pass retained.");
        }
    }
    original_chat_render(native_chat);
}

void __fastcall label_draw_hook(
    SAMP::CFonts* native_fonts, void*, ID3DXSprite* sprite, const char* native_text, RECT label_rect, int flags, DWORD text_color, BOOL draw_shadow) noexcept {
    const auto caller_address = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    if (runtime->hooks_are_active.load(std::memory_order_acquire) && runtime->options.labels && sprite && flags == 0x101 &&
        caller_address == runtime->module_base + label_font_return_rva) {
        bool unicode_was_submitted = false;
        try {
            unicode_was_submitted = try_draw_unicode_label(native_fonts, sprite, native_text, label_rect, text_color, draw_shadow);
        } catch (...) {
            runtime->diagnostics.label_exception.write(Logger::Level::error, "Labels", "Exception in Unicode label callback, native text retained.");
        }
        if (unicode_was_submitted) {
            runtime->diagnostics.label_draw.write(Logger::Level::info, "Labels", "Unicode label submitted through native sprite batch.");
            return;
        }
    }
    original_label_draw(native_fonts, sprite, native_text, label_rect, flags, text_color, draw_shadow);
}

void __fastcall fonts_lost_hook(SAMP::CFonts* native_fonts, void*) noexcept {
    if (!runtime->hooks_are_active.load(std::memory_order_acquire)) {
        original_fonts_lost(native_fonts);
        return;
    }
    runtime->device_is_lost.store(true, std::memory_order_release);
    if (runtime->render_thread_id.load() == GetCurrentThreadId()) {
        runtime->renderer.invalidate_device();
    }
    original_fonts_lost(native_fonts);
    Logger::write(Logger::Level::info, "Device", "Native device lost, Unicode textures invalidated.");
}

void __fastcall fonts_reset_hook(SAMP::CFonts* native_fonts, void*) noexcept {
    original_fonts_reset(native_fonts);
    if (!runtime->hooks_are_active.load(std::memory_order_acquire)) {
        return;
    }
    const auto render_thread_id = runtime->render_thread_id.load();
    if (render_thread_id == 0 || render_thread_id == GetCurrentThreadId()) {
        runtime->device_is_lost.store(false, std::memory_order_release);
    }
    Logger::write(Logger::Level::info, "Device", "Native device reset, Unicode upload will resume lazily.");
}

// Hook registration is reversible before activation; published state is retained
bool hook_call_succeeded(MH_STATUS status, const char* operation, std::uintptr_t rva) noexcept {
    if (status == MH_OK) {
        return true;
    }
    std::array<char, 256> diagnostic{};
    if (rva != 0) {
        std::snprintf(
            diagnostic.data(), diagnostic.size(), "%s at samp.dll+0x%08lx: %s", operation, static_cast<unsigned long>(rva), MH_StatusToString(status));
    } else {
        std::snprintf(diagnostic.data(), diagnostic.size(), "%s: %s", operation, MH_StatusToString(status));
    }
    Logger::write_code(Logger::Level::error, "Hooks", diagnostic.data(), static_cast<std::uint32_t>(status));
    return false;
}

struct HookBinding {
    std::uintptr_t rva;
    void* replacement;
    void** original;
};
using RegisteredHooks = std::array<HookBinding, 5>;

bool register_native_hooks(ClientRuntime& candidate, RegisteredHooks& hooks, std::size_t& registered_count) {
    const auto create = [&](HookBinding hook) {
        const auto status = MH_CreateHook(reinterpret_cast<void*>(candidate.module_base + hook.rva), hook.replacement, hook.original);
        if (!hook_call_succeeded(status, "MH_CreateHook", hook.rva)) {
            return false;
        }
        hooks[registered_count++] = hook;
        return true;
    };
    if (!create({fonts_lost_rva, reinterpret_cast<void*>(&fonts_lost_hook), reinterpret_cast<void**>(&original_fonts_lost)}) ||
        !create({fonts_reset_rva, reinterpret_cast<void*>(&fonts_reset_hook), reinterpret_cast<void**>(&original_fonts_reset)})) {
        for (std::size_t i = 0; i < registered_count; ++i) {
            MH_RemoveHook(reinterpret_cast<void*>(candidate.module_base + hooks[i].rva));
        }
        return false;
    }
    if (candidate.options.labels && !create({little_draw_rva, reinterpret_cast<void*>(&label_draw_hook), reinterpret_cast<void**>(&original_label_draw)})) {
        candidate.options.labels = false;
    }
    if (candidate.options.chat) {
        const auto chat_group_start = registered_count;
        if (!create({chat_add_rva, reinterpret_cast<void*>(&chat_add_hook), reinterpret_cast<void**>(&original_chat_add)}) ||
            !create({chat_render_rva, reinterpret_cast<void*>(&chat_render_hook), reinterpret_cast<void**>(&original_chat_render)})) {
            while (registered_count > chat_group_start) {
                MH_RemoveHook(reinterpret_cast<void*>(candidate.module_base + hooks[--registered_count].rva));
            }
            candidate.options.chat = false;
        }
    }
    return true;
}

bool activate_native_hooks(ClientRuntime& candidate, HMODULE client_module, const RegisteredHooks& hooks, std::size_t registered_count) {
    bool activation_succeeded = candidate.options.labels || candidate.options.chat;
    runtime = &candidate;
    HMODULE pinned = nullptr;
    if (activation_succeeded) {
        constexpr DWORD pin_flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN;
        if (!GetModuleHandleExW(pin_flags, reinterpret_cast<LPCWSTR>(&label_draw_hook), &pinned)) {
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
        for (std::size_t i = 0; i < registered_count; ++i) {
            const auto& hook = hooks[i];
            const auto status = MH_QueueEnableHook(reinterpret_cast<void*>(candidate.module_base + hook.rva));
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
        for (std::size_t i = 0; i < registered_count; ++i) {
            MH_DisableHook(reinterpret_cast<void*>(candidate.module_base + hooks[i].rva));
        }
    }
    return activation_succeeded;
}
} // namespace

#ifdef SAVI_FIXTURE_BUILD
bool verify_chat_api_access() noexcept {
    try {
        NativeChatHistory before{}, after{};
        const std::string text(chat_text_byte_limit, 'A');
        auto& inserted = after.back();
        std::memcpy(inserted.m_szText, text.data(), text.size());
        inserted.m_nType = SAMP::CChat::ENTRY_TYPE_INFO;
        inserted.m_textColor = 0xff112233;
        inserted.m_prefixColor = 0xff445566;
        std::string_view stored;
        const ChatInsertionMetadata insertion{inserted.m_nType, inserted.m_textColor, inserted.m_prefixColor, false, 1};
        if (!view_chat_row_text(inserted, stored) || stored != text || !matches_native_chat_insertion(before, after, insertion, text, {})) {
            return false;
        }
        inserted.unused[0] = 'X';
        if (view_chat_row_text(inserted, stored)) {
            return false;
        }
        inserted.unused[0] = 0;
        after.front().unused[63] = 1;
        if (matches_native_chat_insertion(before, after, insertion, text, {}) || chat_history_matches(before, after)) {
            return false;
        }

        // Cross the native byte-72 split inside a three-byte UTF-8 sequence.
        after = {};
        const std::string split_text = std::string(71, 'A') + "\xe1\xba\xbfsuffix";
        auto& first = after[after.size() - 2];
        auto& last = after.back();
        std::memcpy(first.m_szText, split_text.data(), native_chat_split_byte);
        std::memcpy(last.m_szText, split_text.data() + native_chat_split_byte, split_text.size() - native_chat_split_byte);
        std::memcpy(first.m_szPrefix, "Fixture:", sizeof("Fixture:"));
        first.m_nType = last.m_nType = SAMP::CChat::ENTRY_TYPE_CHAT;
        const ChatInsertionMetadata split_insertion{SAMP::CChat::ENTRY_TYPE_CHAT, 0, 0, true, 2};
        if (!matches_native_chat_insertion(before, after, split_insertion, split_text, "Fixture")) {
            return false;
        }
        after.front() = first;
        if (matches_native_chat_insertion(before, after, split_insertion, split_text, "Fixture")) {
            return false;
        }

        // Supply a byte image, avoiding CChat's native constructor and destructor.
        std::array<std::byte, sizeof(SAMP::CChat)> chat_bytes{};
        std::array<std::byte, scrollbar_position_offset + sizeof(int)> scrollbar_bytes{};
        auto* chat = reinterpret_cast<SAMP::CChat*>(chat_bytes.data());
        auto* scrollbar = reinterpret_cast<CDXUTScrollBar*>(scrollbar_bytes.data());
        auto* fonts = reinterpret_cast<SAMP::CFonts*>(chat_bytes.data());
        auto* sprite = reinterpret_cast<ID3DXSprite*>(chat_bytes.data());
        const auto store = [&](std::size_t offset, const auto& value) {
            std::memcpy(chat_bytes.data() + offset, &value, sizeof(value));
        };
        store(offsetof(SAMP::CChat, m_nPageSize), 10u);
        store(offsetof(SAMP::CChat, m_nMode), int{SAMP::CChat::DISPLAY_MODE_NORMAL});
        store(offsetof(SAMP::CChat, m_bTimestamps), true);
        store(offsetof(SAMP::CChat, m_pScrollbar), scrollbar);
        store(offsetof(SAMP::CChat, m_pFontRenderer), fonts);
        store(offsetof(SAMP::CChat, m_pTextSprite), sprite);
        store(offsetof(SAMP::CChat, m_nCharHeight), long{19});
        store(offsetof(SAMP::CChat, m_nTimestampWidth), long{78});
        const int scroll_position = 90;
        std::memcpy(scrollbar_bytes.data() + scrollbar_position_offset, &scroll_position, sizeof(scroll_position));
        ChatViewport viewport;
        if (!read_chat_viewport(chat, viewport) || viewport.visible_row_count != 10 || viewport.mode != SAMP::CChat::DISPLAY_MODE_NORMAL ||
            !viewport.timestamps_enabled || viewport.fonts != fonts || viewport.sprite != sprite || viewport.line_height_px != 19 ||
            viewport.timestamp_width_px != 78 || viewport.first_visible_row != scroll_position) {
            return false;
        }
        store(offsetof(SAMP::CChat, m_nMode), int{SAMP::CChat::DISPLAY_MODE_OFF});
        if (read_chat_viewport(chat, viewport)) {
            return false;
        }
        store(offsetof(SAMP::CChat, m_nMode), int{SAMP::CChat::DISPLAY_MODE_NORMAL});
        store(offsetof(SAMP::CChat, m_pScrollbar), static_cast<CDXUTScrollBar*>(nullptr));
        return !read_chat_viewport(chat, viewport) && !read_chat_viewport(nullptr, viewport);
    } catch (...) {
        return false;
    }
}

bool verify_history_retention() noexcept {
    try {
        ChatHistory history;
        NativeChatHistory native_snapshot{};
        CapturedChatMessage boundary;
        boundary.native_rows.resize(2);
        std::memcpy(boundary.native_rows.front().m_szPrefix, "Fixture:", sizeof("Fixture:"));
        boundary.first_row_header = boundary.native_rows.front();
        const std::string original = std::string(71, 'A') + "\xe1\xba\xbfsuffix";
        auto decoded = Unicode::decode_text(original, 0xffffffff, 144);
        if (decoded.status != Unicode::TextStatus::ready) {
            return false;
        }
        boundary.logical_text = decoded.value;
        append_captured_message(history, std::move(boundary), native_snapshot);
        for (unsigned i = 0; i < 98; ++i) {
            append_captured_message(history, CapturedChatMessage{{NativeChatRow{}}, {}}, native_snapshot);
        }
        if (history.native_row_count != 100 || history.captured_messages.front().native_rows.size() != 2) {
            return false;
        }
        append_captured_message(history, CapturedChatMessage{{NativeChatRow{}}, {}}, native_snapshot);
        const auto& partial = history.captured_messages.front();
        if (partial.native_rows.size() != 1 || !partial.logical_text || *partial.logical_text != decoded.value ||
            std::strcmp(partial.first_row_header.m_szPrefix, "Fixture:") || partial.native_rows.front().m_szPrefix[0]) {
            return false;
        }
        append_captured_message(history, CapturedChatMessage{{NativeChatRow{}}, {}}, native_snapshot);
        if (history.native_row_count != 100 || history.captured_messages.front().logical_text) {
            return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}
#endif

bool install(const Options& options) noexcept {
    if (!options.enabled || (!options.labels && !options.chat)) {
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

        auto candidate = std::make_unique<ClientRuntime>();
        candidate->options = options;
        candidate->options.labels = options.labels && label_sites_match(reference.module);
        candidate->options.chat = options.chat && chat_sites_match(reference.module);
        if (!candidate->options.labels && !candidate->options.chat) {
            Logger::write(Logger::Level::warning, "Client", "Neither surface has verified live sites, original paths retained.");
            return false;
        }
        candidate->module_base = reinterpret_cast<std::uintptr_t>(reference.module);
        if (SAMP::GetBase() != candidate->module_base) {
            Logger::write(Logger::Level::warning, "Client", "SAMP-API module base differs from the verified DL-R1 image, hooks disabled.");
            return false;
        }

        const auto minhook_status = MH_Initialize();
        if (minhook_status != MH_OK && minhook_status != MH_ERROR_ALREADY_INITIALIZED) {
            hook_call_succeeded(minhook_status, "MH_Initialize", 0);
            return false;
        }

        RegisteredHooks hooks{};
        std::size_t registered_count = 0;
        if (!register_native_hooks(*candidate, hooks, registered_count)) {
            Logger::write(Logger::Level::error, "Hooks", "Device hooks unavailable, original paths retained.");
            return false;
        }

        // Activation publishes runtime before enabling hooks. Keep it alive even
        // if activation fails, callbacks may already hold this published state.
        auto* published_runtime = candidate.release();
        if (!activate_native_hooks(*published_runtime, reference.module, hooks, registered_count)) {
            Logger::write(Logger::Level::error, "Hooks", "Hook installation failed, original paths retained.");
            return false;
        }

        published_runtime->hooks_are_active.store(true, std::memory_order_release);
        Logger::write(Logger::Level::info, "Hooks", published_runtime->options.labels ? "Verified DL-R1 label hooks active." : "Labels remain native.");
        Logger::write(Logger::Level::info, "Hooks", published_runtime->options.chat ? "Verified DL-R1 chat hooks active." : "Chat remains native.");
        return true;
    } catch (...) {
        Logger::write(Logger::Level::error, "Client", "Unicode initialization unavailable, original paths retained.");
        return false;
    }
}

} // namespace SAVi::Client
