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

#include "unicode/renderer.hpp"

#include "common/types.hpp"
#include "common/scope_exit.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <utility>

namespace SAVi::Unicode {
namespace {

using Microsoft::WRL::ComPtr;

// Layout resources and raster geometry

struct TextLayoutResources {
    ComPtr<IDWriteTextFormat> format;
    ComPtr<IDWriteTextLayout> layout;
    ComPtr<IDWriteTextLayout2> fallback_layout;
};

struct RasterBounds {
    float left_px = 0;
    float top_px = 0;
    UINT32 width_px = 0;
    UINT32 height_px = 0;
    UINT stride_bytes = 0;
    UINT pixel_bytes = 0;
};

// Device identity and result diagnostics

bool same_device_identity(IDirect3DDevice9* left, IDirect3DDevice9* right) noexcept {
    if (!left || !right) {
        return false;
    }

    if (left == right) {
        return true;
    }

    ComPtr<IUnknown> left_identity, right_identity;

    if (FAILED(left->QueryInterface(IID_PPV_ARGS(left_identity.GetAddressOf()))) || !left_identity) {
        return false;
    }

    if (FAILED(right->QueryInterface(IID_PPV_ARGS(right_identity.GetAddressOf()))) || !right_identity) {
        return false;
    }

    return left_identity.Get() == right_identity.Get();
}

bool renderer_call_succeeded(HRESULT result, const char* operation, Logger::OnceNotice& failure_notice) noexcept {
    if (FAILED(result)) {
        failure_notice.write_code(Logger::Level::error, "Renderer", operation, static_cast<U32>(result));
        return false;
    }

    return true;
}

D2D1_COLOR_F color_from_argb(U32 argb) noexcept {
    return D2D1::ColorF(argb & 0x00ffffffu, ((argb >> 24) & 0xffu) / 255.0f);
}

// Layout input validation

bool is_valid_text_style(const TextStyle& style) noexcept {
    if (style.font_family.empty() || style.font_family.size() > 128 || style.font_family.find(L'\0') != std::wstring::npos) {
        return false;
    }

    if (style.locale.empty() || style.locale.size() > 85 || style.locale.find(L'\0') != std::wstring::npos) {
        return false;
    }

    if (!std::isfinite(style.font_size) || style.font_size < 1 || style.font_size > 256) {
        return false;
    }

    if (!std::isfinite(style.max_width) || style.max_width < 1 || style.max_width > (style.hit_testing ? 16380 : 4096)) {
        return false;
    }

    if (!std::isfinite(style.max_height) || style.max_height < 1 || style.max_height > 4096) {
        return false;
    }

    if (!std::isfinite(style.tab_stop_px) || style.tab_stop_px < 0 || style.tab_stop_px > 4096) {
        return false;
    }

    return std::isfinite(style.shadow_offset) && style.shadow_offset >= 0 && style.shadow_offset <= 8;
}

bool is_valid_styled_text(const StyledText& text) noexcept {
    if (text.text.empty() || text.text.size() > max_input_bytes) {
        return false;
    }

    for (Size code_unit_index = 0; code_unit_index < text.text.size(); ++code_unit_index) {
        const wchar_t code_unit = text.text[code_unit_index];

        if (code_unit == 0) {
            return false;
        }

        if (code_unit >= 0xd800 && code_unit <= 0xdbff) {
            ++code_unit_index;

            if (code_unit_index >= text.text.size()) {
                return false;
            }

            const wchar_t low_surrogate = text.text[code_unit_index];

            if (low_surrogate < 0xdc00 || low_surrogate > 0xdfff) {
                return false;
            }
        } else if (code_unit >= 0xdc00 && code_unit <= 0xdfff) {
            return false;
        }
    }

    Size span_end = 0;

    for (const auto& span : text.colors) {
        if (span.start != span_end || span.length == 0 || span.length > text.text.size() - span_end) {
            return false;
        }

        span_end += span.length;

        if (span_end < text.text.size() && text.text[span_end] >= 0xdc00 && text.text[span_end] <= 0xdfff) {
            return false;
        }
    }

    return span_end == text.text.size();
}

// DirectWrite layout and raster helpers

bool build_text_layout(
    IDWriteFactory2* factory,
    IDWriteFontFallback* fallback,
    const StyledText& text,
    const TextStyle& style,
    TextLayoutResources& resources,
    Logger::OnceNotice& failure_notice) {
    auto& format = resources.format;

    if (style.font_weight < 1 || style.font_weight > 999) {
        failure_notice.write(Logger::Level::warning, "Renderer", "Font weight outside the supported range, layout skipped.");
        return false;
    }

    if (!renderer_call_succeeded(
            factory->CreateTextFormat(
                style.font_family.c_str(),
                nullptr,
                static_cast<DWRITE_FONT_WEIGHT>(style.font_weight),
                style.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,
                style.font_size,
                style.locale.c_str(),
                format.GetAddressOf()),
            "IDWriteFactory2::CreateTextFormat",
            failure_notice)) {
        return false;
    }

    if (!renderer_call_succeeded(
            format->SetWordWrapping(style.wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP),
            "IDWriteTextFormat::SetWordWrapping",
            failure_notice)) {
        return false;
    }

    if (style.tab_stop_px > 0 && !renderer_call_succeeded(format->SetIncrementalTabStop(style.tab_stop_px), "SetIncrementalTabStop", failure_notice)) {
        return false;
    }

    if (!renderer_call_succeeded(
            format->SetTextAlignment(style.centered ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING),
            "IDWriteTextFormat::SetTextAlignment",
            failure_notice)) {
        return false;
    }

    if (style.line_height != 0) {
        if (!std::isfinite(style.line_height) || !std::isfinite(style.baseline) || style.line_height <= 0 || style.baseline <= 0 ||
            style.baseline > style.line_height) {
            return false;
        }

        if (!renderer_call_succeeded(
                format->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, style.line_height, style.baseline),
                "IDWriteTextFormat::SetLineSpacing",
                failure_notice)) {
            return false;
        }
    }

    auto& layout = resources.layout;
    auto& fallback_layout = resources.fallback_layout;

    if (!renderer_call_succeeded(
            factory->CreateTextLayout(
                text.text.data(), static_cast<UINT32>(text.text.size()), format.Get(), style.max_width, style.max_height, layout.GetAddressOf()),
            "IDWriteFactory2::CreateTextLayout",
            failure_notice)) {
        return false;
    }

    if (!renderer_call_succeeded(layout.As(&fallback_layout), "IDWriteTextLayout::QueryInterface", failure_notice)) {
        return false;
    }

    if (!renderer_call_succeeded(fallback_layout->SetFontFallback(fallback), "IDWriteTextLayout2::SetFontFallback", failure_notice)) {
        return false;
    }

    return true;
}

bool measure_raster_bounds(const TextStyle& style, const DWRITE_TEXT_METRICS& metrics, const DWRITE_OVERHANG_METRICS& overhang, RasterBounds& bounds) noexcept {
    const float outline_extent = style.outline ? style.shadow_offset : 0;
    const float left = std::floor(std::min(metrics.left, -overhang.left) - outline_extent) - 1;
    const float top = std::floor(std::min(metrics.top, -overhang.top) - outline_extent) - 1;
    const float layout_width = style.hit_testing ? metrics.widthIncludingTrailingWhitespace : style.max_width;
    const float layout_height = style.hit_testing ? metrics.height : style.max_height;
    const float right = std::ceil(std::max(metrics.left + metrics.widthIncludingTrailingWhitespace, layout_width + overhang.right) + style.shadow_offset) + 1;
    const float bottom = std::ceil(std::max(metrics.top + metrics.height, layout_height + overhang.bottom) + style.shadow_offset) + 1;

    if (!std::isfinite(left) || !std::isfinite(top) || !std::isfinite(right) || !std::isfinite(bottom) || right <= left || bottom <= top ||
        right - left > (style.hit_testing ? 16384 : 4096) || bottom - top > 4096) {
        return false;
    }

    bounds.left_px = left;
    bounds.top_px = top;
    bounds.width_px = static_cast<UINT32>(right - left);
    bounds.height_px = static_cast<UINT32>(bottom - top);
    bounds.stride_bytes = bounds.width_px * 4;
    bounds.pixel_bytes = bounds.stride_bytes * bounds.height_px;
    return bounds.pixel_bytes <= Renderer::cache_byte_limit;
}

void draw_layout_shadow(ID2D1RenderTarget& target, IDWriteTextLayout& layout, ID2D1Brush& brush, const TextStyle& style, const RasterBounds& bounds) noexcept {
    if (style.shadow_offset <= 0) {
        return;
    }

    if (!style.outline) {
        target.DrawTextLayout(D2D1::Point2F(-bounds.left_px + style.shadow_offset, -bounds.top_px + style.shadow_offset), &layout, &brush);
        return;
    }

    const D2D1_POINT_2F offsets[] = {
        {-style.shadow_offset, 0}, {style.shadow_offset, 0}, {0, -style.shadow_offset}, {0, style.shadow_offset}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    const unsigned shadow_sample_count = style.shadow_offset == 2 ? 8 : 4;

    for (unsigned sample_index = 0; sample_index < shadow_sample_count; ++sample_index) {
        const auto offset = offsets[sample_index];
        target.DrawTextLayout(D2D1::Point2F(-bounds.left_px + offset.x, -bounds.top_px + offset.y), &layout, &brush);
    }
}

void copy_straight_alpha_pixels(const PreparedText& prepared, const D3DLOCKED_RECT& locked) noexcept {
    for (UINT y = 0; y < prepared.height; ++y) {
        const auto* source = prepared.pixels.data() + y * prepared.width * 4;
        auto* destination = static_cast<U8*>(locked.pBits) + y * locked.Pitch;

        for (UINT x = 0; x < prepared.width; ++x) {
            const auto alpha = source[x * 4 + 3];

            for (UINT channel = 0; channel < 3; ++channel) {
                if (alpha == 0) {
                    destination[x * 4 + channel] = 0;
                    continue;
                }

                const unsigned premultiplied_channel = source[x * 4 + channel];
                const unsigned straight_channel = (premultiplied_channel * 255u + alpha / 2u) / alpha;
                destination[x * 4 + channel] = static_cast<U8>(std::min(255u, straight_channel));
            }

            destination[x * 4 + 3] = alpha;
        }
    }
}

bool collect_layout_breaks(IDWriteTextLayout& layout, PreparedText& result, Logger::OnceNotice& failure_notice) {
    UINT32 line_count = 0;
    HRESULT probe = layout.GetLineMetrics(nullptr, 0, &line_count);

    if ((FAILED(probe) && probe != HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)) || line_count == 0) {
        failure_notice.write_code(
            Logger::Level::warning, "Renderer", "IDWriteTextLayout::GetLineMetrics probe returned no usable lines", static_cast<U32>(probe));
        return false;
    }

    std::vector<DWRITE_LINE_METRICS> lines(line_count);

    if (!renderer_call_succeeded(layout.GetLineMetrics(lines.data(), line_count, &line_count), "IDWriteTextLayout::GetLineMetrics", failure_notice)) {
        return false;
    }

    UINT32 code_unit_end = 0;

    for (const auto& line : lines) {
        code_unit_end += line.length;
        result.line_ends.push_back(code_unit_end);
    }

    UINT32 cluster_count = 0;
    probe = layout.GetClusterMetrics(nullptr, 0, &cluster_count);

    if ((FAILED(probe) && probe != HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER)) || cluster_count == 0) {
        failure_notice.write_code(
            Logger::Level::warning, "Renderer", "IDWriteTextLayout::GetClusterMetrics probe returned no usable clusters", static_cast<U32>(probe));
        return false;
    }

    std::vector<DWRITE_CLUSTER_METRICS> clusters(cluster_count);

    if (!renderer_call_succeeded(
            layout.GetClusterMetrics(clusters.data(), cluster_count, &cluster_count), "IDWriteTextLayout::GetClusterMetrics", failure_notice)) {
        return false;
    }

    code_unit_end = 0;

    for (const auto& cluster : clusters) {
        code_unit_end += cluster.length;
        result.cluster_ends.push_back(code_unit_end);
    }

    return true;
}

} // namespace

// Prepared layout hit testing

bool PreparedText::hit_position(U32 position, Hit& hit) const noexcept {
    if (!layout_) {
        return false;
    }

    DWRITE_HIT_TEST_METRICS metrics{};

    if (FAILED(layout_->HitTestTextPosition(position, FALSE, &hit.x, &hit.y, &metrics))) {
        return false;
    }

    hit.width = metrics.width;
    hit.height = metrics.height;
    hit.position = metrics.textPosition;
    hit.length = metrics.length;
    hit.trailing = false;
    return true;
}

bool PreparedText::hit_point(float x, float y, Hit& hit) const noexcept {
    if (!layout_) {
        return false;
    }

    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS metrics{};

    if (FAILED(layout_->HitTestPoint(x, y, &trailing, &inside, &metrics))) {
        return false;
    }

    hit = {metrics.left, metrics.top, metrics.width, metrics.height, metrics.textPosition, metrics.length, trailing != FALSE};
    return true;
}

bool PreparedText::hit_range(U32 start, U32 length, std::vector<Hit>& hits) const noexcept {
    hits.clear();

    if (!layout_ || !length) {
        return false;
    }

    try {
        UINT32 count = 0;
        layout_->HitTestTextRange(start, length, 0, 0, nullptr, 0, &count);
        std::vector<DWRITE_HIT_TEST_METRICS> metrics(count);

        if (!count || FAILED(layout_->HitTestTextRange(start, length, 0, 0, metrics.data(), count, &count))) {
            return false;
        }

        for (UINT32 i = 0; i < count; ++i) {
            const auto& metric = metrics[i];
            hits.push_back({metric.left, metric.top, metric.width, metric.height, metric.textPosition, metric.length, false});
        }

        return true;
    } catch (...) {
        hits.clear();
        return false;
    }
}

// Renderer lifetime and initialization

Renderer::~Renderer() {
    assert(render_thread_id_ == 0 || render_thread_id_ == GetCurrentThreadId());
    release();
}

bool Renderer::initialize() noexcept {
    if (render_thread_id_ != 0) {
        if (render_thread_id_ != GetCurrentThreadId()) {
            thread_notice_.write(Logger::Level::warning, "Renderer", "Initialization called from another thread, renderer unchanged.");
            return false;
        }

        return true;
    }

    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    if (FAILED(com) && com != RPC_E_CHANGED_MODE) {
        initialization_notice_.write_code(Logger::Level::error, "Renderer", "CoInitializeEx", static_cast<U32>(com));
        return false;
    }

    com_apartment_owned_ = SUCCEEDED(com);
    render_thread_id_ = GetCurrentThreadId();

    if (!renderer_call_succeeded(
            DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory2), reinterpret_cast<IUnknown**>(dwrite_factory_.GetAddressOf())),
            "DWriteCreateFactory",
            initialization_notice_)) {
        release();
        return false;
    }

    if (!renderer_call_succeeded(
            dwrite_factory_->GetSystemFontFallback(font_fallback_.GetAddressOf()), "IDWriteFactory2::GetSystemFontFallback", initialization_notice_)) {
        release();
        return false;
    }

    if (!renderer_call_succeeded(
            D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_factory_.GetAddressOf()), "D2D1CreateFactory", initialization_notice_)) {
        release();
        return false;
    }

    if (!renderer_call_succeeded(
            CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic_factory_.GetAddressOf())),
            "CoCreateInstance(WIC)",
            initialization_notice_)) {
        release();
        return false;
    }

    Logger::write(Logger::Level::info, "Renderer", "DirectWrite, Direct2D and WIC initialized on the render thread.");
    return true;
}

// CPU layout preparation and measurement

std::shared_ptr<const PreparedText> Renderer::prepare(const StyledText& text, const TextStyle& style) noexcept {
    if (render_thread_id_ != GetCurrentThreadId() || !dwrite_factory_) {
        input_notice_.write(Logger::Level::warning, "Renderer", "Preparation requires the initialized render thread, request skipped.");
        return {};
    }

    if (!is_valid_text_style(style)) {
        input_notice_.write(Logger::Level::warning, "Renderer", "Text style contains an invalid font, locale or geometry, request skipped.");
        return {};
    }

    if (!is_valid_styled_text(text)) {
        input_notice_.write(Logger::Level::warning, "Renderer", "UTF-16 text or color spans violate the layout contract, request skipped.");
        return {};
    }

    try {
        for (auto entry_iterator = cache_.begin(); entry_iterator != cache_.end(); ++entry_iterator) {
            if (entry_iterator->text == text && entry_iterator->style == style) {
                auto cached_text = entry_iterator->prepared;
                cache_.splice(cache_.begin(), cache_, entry_iterator);
                return cached_text;
            }
        }

        auto prepared = rasterize(text, style);

        if (!prepared) {
            raster_notice_.write(Logger::Level::warning, "Renderer", "Layout or raster constraints rejected the request, native rendering retained.");
            return {};
        }

        const auto accounted_byte_count = prepared->pixels.size() + text.text.size() * sizeof(wchar_t) + text.colors.size() * sizeof(ColorSpan) +
            (prepared->line_ends.size() + prepared->cluster_ends.size()) * sizeof(U32) + (style.font_family.size() + style.locale.size()) * sizeof(wchar_t) +
            sizeof(CacheEntry) + sizeof(PreparedText);

        if (accounted_byte_count > cache_byte_limit) {
            budget_notice_.write(Logger::Level::warning, "Renderer", "Prepared text exceeds the CPU/GPU cache budget, request skipped.");
            return {};
        }

        while (!cache_.empty() && (cache_bytes_ + accounted_byte_count > cache_byte_limit || cache_.size() >= cache_entry_limit)) {
            cache_bytes_ -= cache_.back().accounted_bytes;
            cache_.pop_back();
        }

        cache_.push_front({text, style, prepared, accounted_byte_count});
        cache_bytes_ += accounted_byte_count;
        return prepared;
    } catch (...) {
        exception_notice_.write(Logger::Level::error, "Renderer", "Exception during text preparation, native rendering retained.");
        return {};
    }
}

std::shared_ptr<const PreparedText> Renderer::measure(const StyledText& text, const TextStyle& style) noexcept {
    if (render_thread_id_ != GetCurrentThreadId() || !dwrite_factory_ || !is_valid_text_style(style) || !is_valid_styled_text(text)) {
        return {};
    }

    try {
        TextLayoutResources resources;

        if (!build_text_layout(dwrite_factory_.Get(), font_fallback_.Get(), text, style, resources, raster_notice_)) {
            return {};
        }

        DWRITE_TEXT_METRICS metrics{};

        if (FAILED(resources.layout->GetMetrics(&metrics))) {
            return {};
        }

        auto result = std::make_shared<PreparedText>();
        result->advance_width = metrics.widthIncludingTrailingWhitespace;
        result->layout_height = metrics.height;
        result->layout_ = resources.layout;

        if (!collect_layout_breaks(*resources.layout.Get(), *result, raster_notice_)) {
            return {};
        }

        return result;
    } catch (...) {
        return {};
    }
}

// GPU upload and screen drawing

Renderer::UploadedText Renderer::upload(const StyledText& text, const TextStyle& style, IDirect3DDevice9* device) noexcept {
    if (render_thread_id_ != GetCurrentThreadId() || !device) {
        upload_notice_.write(Logger::Level::warning, "Renderer", "Upload rejected: wrong thread or missing native device.");
        return {};
    }

    const HRESULT device_status = device->TestCooperativeLevel();

    if (device_status != D3D_OK) {
        upload_notice_.write_code(
            Logger::Level::warning, "Renderer", "IDirect3DDevice9::TestCooperativeLevel, upload deferred", static_cast<U32>(device_status));
        return {};
    }

    if (d3d_device_.Get() != device) {
        if (same_device_identity(d3d_device_.Get(), device)) {
            static Logger::OnceNotice alias_notice;
            alias_notice.write(Logger::Level::info, "Renderer", "D3D9 interface aliases share canonical IUnknown; GPU textures retained.");
        } else {
            invalidate_device();
            d3d_device_ = device;
            Logger::write(Logger::Level::info, "Renderer", "Native D3D9 device bound, textures upload lazily.");
        }
    }

    auto prepared = prepare(text, style);

    if (!prepared) {
        return {};
    }

    // prepare() leaves this exact request at the front, on both hits and misses
    auto& entry = cache_.front();

    if (entry.texture) {
        return {prepared, entry.texture.Get()};
    }

    const auto texture_byte_count = prepared->pixels.size();

    if (entry.accounted_bytes + texture_byte_count > cache_byte_limit) {
        budget_notice_.write(Logger::Level::warning, "Renderer", "Texture exceeds the CPU/GPU cache budget, upload skipped.");
        return {};
    }

    while (cache_bytes_ + texture_byte_count > cache_byte_limit && cache_.size() > 1) {
        cache_bytes_ -= cache_.back().accounted_bytes;
        cache_.pop_back();
    }

    Microsoft::WRL::ComPtr<IDirect3DTexture9> texture;

    if (!renderer_call_succeeded(
            device->CreateTexture(prepared->width, prepared->height, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, texture.GetAddressOf(), nullptr),
            "IDirect3DDevice9::CreateTexture",
            upload_notice_)) {
        return {};
    }

    D3DLOCKED_RECT locked{};

    if (!renderer_call_succeeded(texture->LockRect(0, &locked, nullptr, 0), "IDirect3DTexture9::LockRect", upload_notice_)) {
        return {};
    }

    Common::ScopeExit unlock_texture([&texture]() noexcept {
        texture->UnlockRect(0);
    });

    if (!locked.pBits || locked.Pitch < static_cast<INT>(prepared->width * 4)) {
        upload_notice_.write(Logger::Level::warning, "Renderer", "Locked texture has invalid pixels or pitch, upload skipped.");
        return {};
    }

    copy_straight_alpha_pixels(*prepared, locked);
    const HRESULT unlocked = texture->UnlockRect(0);

    unlock_texture.release();

    if (!renderer_call_succeeded(unlocked, "IDirect3DTexture9::UnlockRect", upload_notice_)) {
        return {};
    }

    entry.texture = std::move(texture);
    entry.texture_bytes = texture_byte_count;
    entry.accounted_bytes += texture_byte_count;
    cache_bytes_ += texture_byte_count;
    return {std::move(prepared), entry.texture.Get()};
}

bool Renderer::draw_screen(
    const UploadedText& text, IDirect3DDevice9* device, float x, float y, RECT clip, const std::vector<RECT>& selection, const RECT* caret) noexcept {

    if (!device || !text.prepared || !text.texture || GetCurrentThreadId() != render_thread_id_) {
        return false;
    }

    Microsoft::WRL::ComPtr<IDirect3DStateBlock9> state;

    if (FAILED(device->CreateStateBlock(D3DSBT_ALL, state.GetAddressOf())) || FAILED(state->Capture())) {
        return false;
    }

    Common::ScopeExit restore_state([&state]() noexcept {
        state->Apply();
    });

    struct Vertex {
        float x, y, z, rhw;
        DWORD color;
        float u, v;
    };
    HRESULT result = S_OK;
    const auto check = [&](HRESULT value) {
        if (FAILED(value)) {
            result = value;
        }
    };

    check(device->SetVertexShader(nullptr));
    check(device->SetPixelShader(nullptr));
    check(device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1));

    check(device->SetRenderState(D3DRS_ZENABLE, FALSE));
    check(device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE));
    check(device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE));
    check(device->SetRenderState(D3DRS_LIGHTING, FALSE));
    check(device->SetRenderState(D3DRS_FOGENABLE, FALSE));
    check(device->SetRenderState(D3DRS_STENCILENABLE, FALSE));
    check(device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE));

    check(device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE));
    check(device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA));
    check(device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA));
    check(device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD));
    check(device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE));

    check(device->SetRenderState(D3DRS_COLORWRITEENABLE, 15));
    check(device->SetRenderState(D3DRS_SCISSORTESTENABLE, TRUE));
    check(device->SetScissorRect(&clip));

    check(device->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE));
    check(device->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE));

    check(device->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT));
    check(device->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT));
    check(device->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE));
    check(device->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP));
    check(device->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP));

    const auto quad = [&](float left, float top, float right, float bottom, DWORD color) {
        const Vertex vertices[] = {
            {left - .5f, top - .5f, 0, 1, color, 0, 0},
            {right - .5f, top - .5f, 0, 1, color, 1, 0},
            {left - .5f, bottom - .5f, 0, 1, color, 0, 1},
            {right - .5f, bottom - .5f, 0, 1, color, 1, 1}};

        if (SUCCEEDED(result)) {
            check(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(Vertex)));
        }
    };

    check(device->SetTexture(0, nullptr));
    check(device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
    check(device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
    check(device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1));
    check(device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE));

    for (const auto& rect : selection) {
        quad(static_cast<float>(rect.left), static_cast<float>(rect.top), static_cast<float>(rect.right), static_cast<float>(rect.bottom), 0xff204880);
    }

    if (caret) {
        quad(static_cast<float>(caret->left), static_cast<float>(caret->top), static_cast<float>(caret->right), static_cast<float>(caret->bottom), 0xffffffff);
    }

    check(device->SetTexture(0, text.texture));
    check(device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE));
    check(device->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE));
    check(device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE));
    check(device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE));
    check(device->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE));
    check(device->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE));

    const auto& prepared = *text.prepared;
    x += prepared.origin_x;
    y += prepared.origin_y;
    quad(x, y, x + prepared.width, y + prepared.height, 0xffffffff);

    const HRESULT restored = state->Apply();
    restore_state.release();
    return SUCCEEDED(result) && SUCCEEDED(restored);
}

// Device and cache invalidation

void Renderer::invalidate_device() noexcept {
    if (render_thread_id_ != GetCurrentThreadId()) {
        thread_notice_.write(Logger::Level::warning, "Renderer", "Cache operation called from another thread, resources unchanged.");
        return;
    }

    for (auto& entry : cache_) {
        entry.texture.Reset();
        entry.accounted_bytes -= entry.texture_bytes;
        cache_bytes_ -= entry.texture_bytes;
        entry.texture_bytes = 0;
    }

    d3d_device_.Reset();
}

void Renderer::clear_cache() noexcept {
    if (render_thread_id_ != GetCurrentThreadId()) {
        thread_notice_.write(Logger::Level::warning, "Renderer", "Cache operation called from another thread, resources unchanged.");
        return;
    }

    cache_.clear();
    cache_bytes_ = 0;
    Logger::write(Logger::Level::info, "Renderer", "CPU and GPU text caches cleared.");
}

// Resource release and rasterization

void Renderer::release() noexcept {
    cache_.clear();
    cache_bytes_ = 0;
    d3d_device_.Reset();
    wic_factory_.Reset();
    d2d_factory_.Reset();
    font_fallback_.Reset();
    dwrite_factory_.Reset();

    if (com_apartment_owned_) {
        CoUninitialize();
    }

    com_apartment_owned_ = false;
    render_thread_id_ = 0;
}

std::shared_ptr<PreparedText> Renderer::rasterize(const StyledText& text, const TextStyle& style) {
    TextLayoutResources text_layout;

    if (!build_text_layout(dwrite_factory_.Get(), font_fallback_.Get(), text, style, text_layout, raster_notice_)) {
        return {};
    }

    auto& layout = text_layout.layout;

    DWRITE_TEXT_METRICS metrics{};
    DWRITE_OVERHANG_METRICS overhang{};

    if (!renderer_call_succeeded(layout->GetMetrics(&metrics), "IDWriteTextLayout::GetMetrics", raster_notice_)) {
        return {};
    }

    if (!renderer_call_succeeded(layout->GetOverhangMetrics(&overhang), "IDWriteTextLayout::GetOverhangMetrics", raster_notice_)) {
        return {};
    }

    const float visible_width = style.wrap ? metrics.width : metrics.widthIncludingTrailingWhitespace;

    if (metrics.height > style.max_height || visible_width > style.max_width) {
        char diagnostic[320]{};
        std::snprintf(
            diagnostic,
            sizeof(diagnostic),
            "Text metrics exceed layout bounds, wrap=%u, width=%.3f, width_with_spaces=%.3f, max_width=%.3f, height=%.3f, max_height=%.3f, font_size=%.3f.",
            static_cast<unsigned>(style.wrap),
            static_cast<double>(visible_width),
            static_cast<double>(metrics.widthIncludingTrailingWhitespace),
            static_cast<double>(style.max_width),
            static_cast<double>(metrics.height),
            static_cast<double>(style.max_height),
            static_cast<double>(style.font_size));
        raster_notice_.write(Logger::Level::warning, "Renderer", diagnostic);
        return {};
    }

    auto prepared_text = std::make_shared<PreparedText>();

    if (style.hit_testing) {
        prepared_text->layout_ = layout;
    }

    prepared_text->advance_width = metrics.widthIncludingTrailingWhitespace;
    prepared_text->layout_height = metrics.height;
    RasterBounds bounds;

    if (!measure_raster_bounds(style, metrics, overhang, bounds)) {
        raster_notice_.write(Logger::Level::warning, "Renderer", "Glyph/shadow bitmap exceeds the raster dimensions or byte budget, raster skipped.");
        return {};
    }

    prepared_text->origin_x = bounds.left_px;
    prepared_text->origin_y = bounds.top_px;
    prepared_text->width = bounds.width_px;
    prepared_text->height = bounds.height_px;

    if (!collect_layout_breaks(*layout.Get(), *prepared_text, raster_notice_)) {
        return {};
    }

    ComPtr<IWICBitmap> bitmap;
    ComPtr<ID2D1RenderTarget> render_target;
    const auto properties =
        D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);

    if (!renderer_call_succeeded(
            wic_factory_->CreateBitmap(prepared_text->width, prepared_text->height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, bitmap.GetAddressOf()),
            "IWICImagingFactory::CreateBitmap",
            raster_notice_)) {
        return {};
    }

    if (!renderer_call_succeeded(
            d2d_factory_->CreateWicBitmapRenderTarget(bitmap.Get(), properties, render_target.GetAddressOf()),
            "ID2D1Factory::CreateWicBitmapRenderTarget",
            raster_notice_)) {
        return {};
    }

    render_target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    ComPtr<ID2D1SolidColorBrush> shadow_brush;
    ComPtr<ID2D1SolidColorBrush> foreground_brush;

    if (!renderer_call_succeeded(
            render_target->CreateSolidColorBrush(color_from_argb(style.shadow_argb), shadow_brush.GetAddressOf()),
            "ID2D1RenderTarget::CreateSolidColorBrush",
            raster_notice_)) {
        return {};
    }

    if (!renderer_call_succeeded(
            render_target->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), foreground_brush.GetAddressOf()),
            "ID2D1RenderTarget::CreateSolidColorBrush",
            raster_notice_)) {
        return {};
    }

    std::vector<ComPtr<ID2D1SolidColorBrush>> color_brushes;
    color_brushes.reserve(text.colors.size());

    for (const auto& span : text.colors) {
        ComPtr<ID2D1SolidColorBrush> brush;

        if (!renderer_call_succeeded(
                render_target->CreateSolidColorBrush(color_from_argb(span.argb), brush.GetAddressOf()),
                "ID2D1RenderTarget::CreateSolidColorBrush",
                raster_notice_)) {
            return {};
        }

        color_brushes.push_back(std::move(brush));
    }

    render_target->BeginDraw();
    render_target->Clear(D2D1::ColorF(0, 0.0f));
    draw_layout_shadow(*render_target.Get(), *layout.Get(), *shadow_brush.Get(), style, bounds);

    HRESULT effect_result = S_OK;

    for (Size span_index = 0; span_index < text.colors.size(); ++span_index) {
        const auto& span = text.colors[span_index];
        effect_result = layout->SetDrawingEffect(color_brushes[span_index].Get(), {span.start, span.length});

        if (FAILED(effect_result)) {
            break;
        }
    }

    if (SUCCEEDED(effect_result)) {
        render_target->DrawTextLayout(D2D1::Point2F(-bounds.left_px, -bounds.top_px), layout.Get(), foreground_brush.Get());
    }

    const HRESULT drawn = render_target->EndDraw();

    if (FAILED(effect_result) || FAILED(drawn)) {
        raster_notice_.write_code(
            Logger::Level::error,
            "Renderer",
            FAILED(effect_result) ? "IDWriteTextLayout::SetDrawingEffect" : "ID2D1RenderTarget::EndDraw",
            static_cast<U32>(FAILED(effect_result) ? effect_result : drawn));
        return {};
    }

    prepared_text->pixels.resize(bounds.pixel_bytes);

    if (!renderer_call_succeeded(
            bitmap->CopyPixels(nullptr, bounds.stride_bytes, bounds.pixel_bytes, prepared_text->pixels.data()), "IWICBitmap::CopyPixels", raster_notice_)) {
        return {};
    }

    return prepared_text;
}

// Shared render-thread and device state

bool RenderContext::claim_thread() noexcept {
    DWORD unclaimed = 0;
    render_thread_id.compare_exchange_strong(unclaimed, GetCurrentThreadId());

    if (render_thread_id.load() != GetCurrentThreadId()) {
        thread_notice.write(Logger::Level::warning, "Client", "Callback is outside the claimed render thread, native path retained.");
        return false;
    }

    return true;
}

void RenderContext::lost() noexcept {
    device_is_lost.store(true, std::memory_order_release);

    if (render_thread_id.load() == GetCurrentThreadId()) {
        renderer.invalidate_device();
    }
}

void RenderContext::reset() noexcept {
    const auto thread = render_thread_id.load();

    if (!thread || thread == GetCurrentThreadId()) {
        device_is_lost.store(false, std::memory_order_release);
    }
}

} // namespace SAVi::Unicode

#if defined(SAVI_BUILD_TESTS)
#include "client_test_access.hpp"

namespace SAVi::Fixtures {
bool same_device_identity(IDirect3DDevice9* left, IDirect3DDevice9* right) noexcept {
    return Unicode::same_device_identity(left, right);
}

} // namespace SAVi::Fixtures
#endif
