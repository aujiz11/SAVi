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
#include <d3d9.h>
#include <wrl/client.h>
#include <array>
#include <string_view>

namespace SAVi::Client {

struct Session;

// Owned snapshot of verified native font metadata; no native font pointer is retained.
struct FontInfo {
    std::array<wchar_t, 32> family{};
    LONG logical_height = 0;
    UINT weight = 0;
    BOOL italic = FALSE;
    TEXTMETRICW metrics{};
};

bool read_font_info(const Session& session, void* font, FontInfo& info) noexcept;

inline constexpr Size label_byte_limit = 2047;
struct LabelDraw {
    void* fonts;
    void* sprite;
    const char* text;
    RECT rect;
    DWORD color;
    BOOL shadow;
};

bool copy_label_text(const char* text, std::array<char, label_byte_limit + 1>& storage, std::string_view& bytes) noexcept;
bool read_label_font(const Session& session, void* fonts, FontInfo& info) noexcept;

// Native sprite submission

bool read_screen_sprite_device(void* sprite, Microsoft::WRL::ComPtr<IDirect3DDevice9>& device) noexcept;
HRESULT draw_sprite(void* sprite, IDirect3DTexture9* texture, float x, float y);
HRESULT flush_sprite(void* sprite);

} // namespace SAVi::Client
