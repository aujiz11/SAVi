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

#include "unicode/labels.hpp"

#include "client/session.hpp"

#include "common/types.hpp"

#include <algorithm>

namespace SAVi::UnicodeLabels {

using Client::label_byte_limit;
using Client::read_screen_sprite_device;

// Label draw entry point

static bool read_label_style(const Client::Session& session, void* fonts, BOOL shadow, const std::wstring& locale, Unicode::TextStyle& style) {
    Client::FontInfo info;

    if (!Client::read_label_font(session, fonts, info)) {
        return false;
    }

    style.font_family = info.family.data();
    style.locale = locale;
    style.font_size = static_cast<float>(info.metrics.tmHeight - info.metrics.tmInternalLeading);
    style.font_weight = info.weight;
    style.italic = info.italic != FALSE;
    style.max_width = 2048;
    style.max_height = 2048;
    style.centered = true;
    style.outline = shadow != FALSE;
    style.shadow_offset = shadow ? 1.0f : 0.0f;
    return true;
}

bool Feature::draw(const Client::LabelDraw& request) noexcept {
    try {
        if (try_draw(request)) {
            diagnostics_.label_draw.write(Logger::Level::info, "Labels", "Unicode label submitted through native sprite batch.");
            return true;
        }
    } catch (...) {
        diagnostics_.label_exception.write(Logger::Level::error, "Labels", "Exception in Unicode label callback, native text retained.");
    }

    return false;
}

// Text preparation and native sprite submission

bool Feature::try_draw(const Client::LabelDraw& request) {
    const auto fonts = request.fonts;
    const auto sprite = request.sprite;
    const auto native_text = request.text;
    const auto label_rect = request.rect;
    const auto text_color = request.color;
    const auto draw_shadow = request.shadow;

    if (rendering_.device_is_lost.load(std::memory_order_acquire) || !rendering_.claim_thread()) {
        return false;
    }

    std::array<char, label_byte_limit + 1> text_copy{};
    std::string_view text_bytes;

    if (!Client::copy_label_text(native_text, text_copy, text_bytes)) {
        diagnostics_.label_input.write(
            Logger::Level::warning,
            "Labels",
            "Label input unreadable or unterminated within its verified bound, native text "
            "retained.");
        return false;
    }

    if (std::none_of(text_bytes.begin(), text_bytes.end(), [](U8 c) {
            return c >= 0x80;
        })) {
        return false;
    }

    const auto decoded = Unicode::decode_text(text_bytes, text_color, label_byte_limit);

    if (decoded.status != Unicode::TextStatus::ready) {
        diagnostics_.invalid_label.write(Logger::Level::warning, "Labels", "Unsupported label bytes, using native text (further notices suppressed).");
        return false;
    }

    if (!rendering_.renderer.initialize()) {
        return false;
    }

    Unicode::TextStyle style;

    if (!read_label_style(session_, fonts, draw_shadow, locale_, style)) {
        return false;
    }

    Microsoft::WRL::ComPtr<IDirect3DDevice9> device;

    if (!read_screen_sprite_device(sprite, device)) {
        return false;
    }

    const auto uploaded = rendering_.renderer.upload(decoded.value, style, device.Get());

    if (!uploaded.texture) {
        return false;
    }

    const HRESULT submitted = Client::draw_sprite(
        sprite,
        uploaded.texture,
        (label_rect.left + label_rect.right) * 0.5f - style.max_width * 0.5f + uploaded.prepared->origin_x,
        static_cast<float>(label_rect.top) + uploaded.prepared->origin_y);

    if (FAILED(submitted)) {
        diagnostics_.label_submit.write_code(
            Logger::Level::error, "Labels", "Native sprite label submission failed, native text retained", static_cast<U32>(submitted));
    }

    return SUCCEEDED(submitted);
}

} // namespace SAVi::UnicodeLabels
