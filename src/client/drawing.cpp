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

#include "client/drawing.hpp"

#include "client/internal.hpp"
#include "client/profiles.hpp"
#include "common/scope_exit.hpp"

#include "unicode/labels.hpp"
#include "unicode/renderer.hpp"
#include "samp/CFonts.h"
#include <intrin.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <limits>
#include <type_traits>

namespace SAVi::Client {

using namespace Profiles;
using namespace Profiles::DlR1;
using namespace Profiles::Gta;
using namespace Profiles::Audio;
using namespace Profiles::Extension136;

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
using SpriteGetTransform = HRESULT(WINAPI*)(void*, D3DMATRIX*);
using SpriteDraw = HRESULT(WINAPI*)(void*, IDirect3DTexture9*, const RECT*, const Vector3*, const Vector3*, D3DCOLOR);

static bool read_font_metrics(const Session& client_runtime, void* font, FontDesc& font_description, TEXTMETRICW& font_metrics) noexcept {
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

bool read_font_info(const Session& session, void* font, FontInfo& info) noexcept {
    FontDesc description{};

    if (!read_font_metrics(session, font, description, info.metrics)) {
        return false;
    }

    std::copy(std::begin(description.face), std::end(description.face), info.family.begin());
    info.logical_height = description.height;
    info.weight = description.weight;
    info.italic = description.italic;
    return true;
}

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

bool read_label_font(const Session& session, void* fonts, FontInfo& info) noexcept {
    static Logger::OnceNotice font_notice;
    SAMP::CFont* font = nullptr;

    if (!read_native_field(fonts, offsetof(SAMP::CFonts, m_pLittleFont), font)) {
        return false;
    }
    if (!read_font_info(session, font, info)) {
        font_notice.write(Logger::Level::warning, "Labels", "Native label font dispatch or metrics unavailable, native text retained.");
        return false;
    }
    const LONG em_height_px = info.metrics.tmHeight - info.metrics.tmInternalLeading;

    if (em_height_px <= 0 || em_height_px > 128) {
        font_notice.write(Logger::Level::warning, "Labels", "Native label font height outside the verified range, native text retained.");
        return false;
    }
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
    read_native_field(renderer, Extension136::label_sprite_offset, batch.sprite);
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
        extension_label_batch && extension_label_batch->sprite && rect && flags == 0x101 && caller == session.extension_base + Extension136::label_return_rva &&
        read_native_field(font, Extension136::font_sprite_offset, sprite) && sprite == extension_label_batch->sprite &&
        read_native_field(reinterpret_cast<void*>(session.module_base), DlR1::fonts_pointer_rva, fonts) &&
        session.labels->draw({fonts, sprite, text, *rect, color, extension_label_batch->shadow})) {
        return 0;
    }

    return original_extension_label_font(font, unused, text, count, rect, flags, color, a, b);
}

static bool extension_label_sites_match(HMODULE module) noexcept {
    return matches_live_bytes(module, Extension136::label_project_rva, Extension136::label_project_bytes) &&
        matches_live_bytes(module, Extension136::label_font_rva, Extension136::label_font_bytes) &&
        matches_live_bytes(module, Extension136::label_call_rva, Extension136::label_caller_bytes) &&
        matches_live_bytes(module, Extension136::sprite_begin_rva, Extension136::sprite_begin_bytes) &&
        matches_live_bytes(module, Extension136::sprite_end_rva, Extension136::sprite_end_bytes);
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

void register_label_hooks(Session& session, HookSet& hooks) {
    if ((session.features.labels || session.features.dialog) &&
        !hooks.create(session, {little_draw_rva, reinterpret_cast<void*>(&label_draw_hook), reinterpret_cast<void**>(&original_label_draw)})) {
        session.features.labels = session.features.dialog = false;
    }
}

void register_extension_label_hooks(Session& session, HookSet& hooks) {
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
                reinterpret_cast<void*>(base + Extension136::label_project_rva)}) ||
        !hooks.create(
            session,
            {0,
                reinterpret_cast<void*>(&extension_label_font_hook),
                reinterpret_cast<void**>(&original_extension_label_font),
                reinterpret_cast<void*>(base + Extension136::label_font_rva)})) {
        hooks.rollback(session, start);
        Logger::write(Logger::Level::warning, "Labels", "Client extension label hooks unavailable; original drawing retained.");
        return;
    }

    pinned_extension_module = pinned;
    session.extension_base = base;
    Logger::write(Logger::Level::info, "Labels", "Verified client extension (1.0.0.136) projected label hooks prepared.");
}

} // namespace SAVi::Client

#if defined(SAVI_BUILD_TESTS)
#include "client_test_access.hpp"

namespace SAVi::Fixtures {
bool extension_label_sites_match(HMODULE module) noexcept {
    return Client::extension_label_sites_match(module);
}
LabelBridgeState exchange_label_bridge(LabelBridgeState replacement) noexcept {
    const LabelBridgeState previous{Client::original_extension_label_project, Client::original_extension_label_font, Client::extension_label_batch};
    Client::original_extension_label_project = replacement.project;
    Client::original_extension_label_font = replacement.font;
    Client::extension_label_batch = static_cast<const Client::ExtensionLabelBatch*>(replacement.batch);
    return previous;
}
const void* label_batch() noexcept {
    return Client::extension_label_batch;
}
void* label_sprite() noexcept {
    return Client::extension_label_batch ? Client::extension_label_batch->sprite : nullptr;
}
void project_label(void* renderer, const void* position, const char* text, DWORD color, BOOL shadow, int placement) noexcept {
    Client::extension_label_project_hook(renderer, nullptr, position, text, color, shadow, placement);
}
int draw_label_font(void* font, void* sprite, const char* text, int count, RECT* bounds, DWORD flags, DWORD color, int x, int y) noexcept {
    return Client::extension_label_font_hook(font, nullptr, sprite, text, count, bounds, flags, color, x, y);
}

} // namespace SAVi::Fixtures
#endif
