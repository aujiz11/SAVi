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

#include "unicode_dialog.hpp"
#include "common/scope_exit.hpp"
#include "logger.hpp"
#include <windowsx.h>
#include <algorithm>
#include <cmath>

namespace SAVi::UnicodeDialog {
namespace {
bool valid_text(const std::string& bytes, Size limit) {
    return Unicode::decode_text(bytes, 0xffffffff, limit).status == Unicode::TextStatus::ready;
}

std::vector<std::string> fields(std::string_view line) {
    std::vector<std::string> result;
    while (!line.empty()) {
        const auto start = line.find_first_not_of('\t');
        if (start == line.npos) {
            result.emplace_back();
            break;
        }
        line.remove_prefix(start);
        const auto end = line.find('\t');
        result.emplace_back(line.substr(0, end));
        if (end == line.npos) {
            break;
        }
        line.remove_prefix(end);
    }
    return result;
}

Unicode::StyledText slice(const Unicode::StyledText& text, U32 start, U32 end) {
    Unicode::StyledText result;
    result.text = text.text.substr(start, end - start);
    result.has_non_ascii = text.has_non_ascii;
    for (const auto& span : text.colors) {
        const auto first = std::max(start, span.start);
        const auto last = std::min(end, span.start + span.length);
        if (last > first) {
            result.colors.push_back({first - start, last - first, span.argb});
        }
    }
    return result;
}
} // namespace

bool Model::editing() const noexcept {
    return request.style == 1 || request.style == 3;
}
bool Model::password() const noexcept {
    return request.style == 3;
}
bool Model::capture(Client::DialogRequest request, Model& model) noexcept {
    try {
        if (request.id < 0 || request.style < 0 || request.style > 5 || !valid_text(request.caption, 64) || !valid_text(request.body, 4095) ||
            !valid_text(request.button1, 255) || !valid_text(request.button2, 255)) {
            return false;
        }
        Model candidate;
        candidate.request = std::move(request);
        if (candidate.request.style == 2 || candidate.request.style >= 4) {
            std::string_view body = candidate.request.body;
            Size columns = 0;
            while (!body.empty()) {
                const auto end = body.find('\n');
                auto line = body.substr(0, end);
                if (!line.empty()) {
                    auto row = candidate.request.style == 2 ? std::vector<std::string>{std::string(line)} : fields(line);
                    if (row.empty() || row.size() > 4 || line.size() > 256) {
                        return false;
                    }
                    for (const auto& cell : row) {
                        if (!valid_text(cell, candidate.request.style == 2 ? 256 : 128)) {
                            return false;
                        }
                    }
                    if (!columns) {
                        columns = row.size();
                    }
                    if (row.size() > columns) {
                        return false;
                    }
                    if (candidate.request.style == 5 && candidate.headers.empty()) {
                        candidate.headers = std::move(row);
                    } else {
                        candidate.rows.push_back(std::move(row));
                    }
                }
                if (end == body.npos) {
                    break;
                }
                body.remove_prefix(end + 1);
            }
        }
        model = std::move(candidate);
        return true;
    } catch (...) {
        return false;
    }
}
bool Model::response(int selected, std::wstring_view draft, std::string& bytes) const noexcept {
    try {
        if (editing()) {
            auto encoded = Unicode::encode_text(draft, byte_limit);
            if (encoded.status != Unicode::TextStatus::ready) {
                return false;
            }
            bytes = std::move(encoded.bytes);
            return true;
        }
        bytes.clear();
        if (selected < 0 || static_cast<Size>(selected) >= rows.size()) {
            return true;
        }
        auto decoded = Unicode::decode_text(rows[selected].front(), 0xffffffff, 256);
        if (decoded.status != Unicode::TextStatus::ready) {
            return false;
        }

        // Match native color removal, truncating only at complete Unicode scalars
        auto& text = decoded.value.text;
        while (true) {
            auto encoded = Unicode::encode_text(text, byte_limit);
            if (encoded.status == Unicode::TextStatus::ready) {
                bytes = std::move(encoded.bytes);
                return true;
            }
            if (text.empty() || encoded.status != Unicode::TextStatus::too_long) {
                return false;
            }
            const auto unit = text.back();
            text.pop_back();
            if (unit >= 0xdc00 && unit <= 0xdfff && !text.empty()) {
                text.pop_back();
            }
        }
    } catch (...) {
        return false;
    }
}

bool Feature::owns(void* owner) const noexcept {
    return model_.request.owner && model_.request.owner == owner && state_.phase != Phase::closed;
}
bool Feature::owns_edit(void* edit) const noexcept {
    return owns(binding_.owner) && model_.editing() && edit && edit == binding_.edit;
}
bool Feature::capture(Client::DialogRequest request) noexcept {
    hidden(model_.request.owner);
    Model candidate;
    if (!Model::capture(std::move(request), candidate)) {
        return false;
    }
    model_ = std::move(candidate);
    binding_.owner = model_.request.owner;
    state_.phase = Phase::opening;
    ++generation_;
    return true;
}
void Feature::shown(void* owner) noexcept {
    if (!owns(owner)) {
        return;
    }
    Client::DialogView view;
    if (!Client::read_dialog_view(session_, owner, view) || !view.active || !Client::synchronize_dialog_rows(session_, view, model_.rows, model_.headers)) {
        block_input("Dialog controls unavailable, Unicode reply blocked.");
        return;
    }
    binding_.edit = view.edit;
    state_.phase = Phase::editing;
    if (!model_.editing()) {
        return;
    }
    if (!Client::attach_window(session_, view.device).ready()) {
        block_input("Dialog window attachment unavailable, Unicode reply blocked.");
        return;
    }
    state_.keyboard_hook = Client::start_keyboard_observer(session_, Client::TextInputOwner::dialog);
    if (!state_.keyboard_hook || !project_input()) {
        block_input("Dialog keyboard capture unavailable, Unicode reply blocked.");
    }
}
void Feature::hidden(void* owner) noexcept {
    if (!owner || owner != model_.request.owner) {
        return;
    }
    if (state_.composing && window_.window) {
        if (const auto context = ImmGetContext(window_.window)) {
            ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
            ImmReleaseContext(window_.window, context);
        }
    }
    Client::stop_keyboard_observer(session_, Client::TextInputOwner::dialog);
    if (state_.dragging && GetCapture() == window_.window) {
        ReleaseCapture();
    }
    if (binding_.edit && model_.editing()) {
        Client::DialogView view;
        if (Client::read_dialog_view(session_, owner, view) && view.edit == binding_.edit && view.id == model_.request.id) {
            Client::project_input(session_, binding_, {}, 0, 0);
        }
    }
    state_ = State{};
    model_ = Model{};
    binding_ = {};
    closing_ = false;
}
bool Feature::response(char button, Client::DialogResponse& response) noexcept {
    if (!owns(binding_.owner) || closing_) {
        return false;
    }
    Client::DialogView view;
    if (!Client::read_dialog_view(session_, binding_.owner, view) || !view.active || view.id != model_.request.id || view.style != model_.request.style) {
        return false;
    }
    // Cancellation remains available during composition or a device/chain failure.
    if (button &&
        (view.obscured || state_.phase != Phase::editing || rendering_.device_is_lost.load(std::memory_order_acquire) || state_.composing ||
            state_.block_enter || state_.replacement_pending ||
            (model_.editing() && (view.edit != binding_.edit || !state_.rendering_available || !Client::owns_input_window(window_))))) {
        input_error("Dialog reply unavailable, Unicode draft retained.");
        return false;
    }
    try {
        response.id = view.id;
        response.selected_row = view.selected_row;
        response.button = button;
        response.generation = generation_;
        if (!model_.response(view.selected_row, state_.buffer.text(), response.bytes)) {
            return false;
        }
        closing_ = true;
        return true;
    } catch (...) {
        return false;
    }
}

bool Feature::text(const Client::DialogTextDraw& draw, int& height, int* width) noexcept {
    if (!owns(binding_.owner)) {
        return false;
    }
    bool submitted = false;
    try {
        std::string bytes;
        if (draw.count < 0) {
            if (!Client::copy_dialog_text(draw.text, 4095, bytes)) {
                return false;
            }
        } else if (draw.count <= 4095 && draw.text) {
            bytes.assign(draw.text, static_cast<Size>(draw.count));
        } else {
            return false;
        }
        height = 0;
        if (width) {
            *width = 0;
        }
        if (bytes.empty() || (!(draw.flags & DT_CALCRECT) && !(draw.color >> 24))) {
            return true;
        }
        Client::DialogView view;
        Unicode::TextStyle style;
        if (!Client::read_dialog_view(session_, binding_.owner, view) || !view.device || !rendering_.claim_thread() || !rendering_.renderer.initialize() ||
            !Client::read_dialog_style(session_, draw.font, locale_, style)) {
            return false;
        }
        D3DVIEWPORT9 viewport{};
        if (FAILED(view.device->GetViewport(&viewport)) || viewport.X || viewport.Y || viewport.Width < 160 || viewport.Height < 120) {
            return false;
        }
        auto decoded = Unicode::decode_text(bytes, draw.color, 4095);
        if (decoded.status != Unicode::TextStatus::ready) {
            return false;
        }
        if (decoded.value.text.empty()) {
            return true;
        }
        style.wrap = draw.body && !(draw.flags & DT_SINGLELINE);
        style.max_width = style.wrap ? std::min(4076.0f, static_cast<float>(viewport.Width) - 80) : 4076;
        style.max_height = 4096;
        style.shadow_offset = draw.shadow ? 1.0f : 0;
        style.outline = draw.shadow;
        if ((draw.color & 0xffffff) == 0) {
            for (auto& color : decoded.value.colors) {
                color.argb = draw.color;
            }
        }
        const auto measured = rendering_.renderer.measure(decoded.value, style);
        if (!measured) {
            return false;
        }
        height = static_cast<int>(std::ceil(measured->layout_height));
        if (width) {
            *width = static_cast<int>(std::ceil(measured->advance_width));
        }
        if (draw.flags & DT_CALCRECT) {
            // The adapter writes the width through its dedicated measurement call
            return true;
        }
        RECT clip{0, 0, static_cast<LONG>(viewport.Width), static_cast<LONG>(viewport.Height)};
        float x = static_cast<float>(draw.rect.left), y = static_cast<float>(draw.rect.top);
        if (draw.flags & DT_CENTER) {
            x += (draw.rect.right - draw.rect.left - measured->advance_width) / 2;
        } else if (draw.flags & DT_RIGHT) {
            x = draw.rect.right - measured->advance_width;
        }
        if (draw.flags & DT_VCENTER) {
            y += (draw.rect.bottom - draw.rect.top - measured->layout_height) / 2;
        }
        if (draw.body) {
            clip = view.rect;
            clip.bottom -= view.button_height + (model_.editing() ? view.edit_height + 15 : 15);
        } else if (!(draw.flags & DT_NOCLIP)) {
            IntersectRect(&clip, &clip, &draw.rect);
        }
        if ((view.style == 2 || view.style >= 4) && draw.rect.top >= view.list_text_rect.top && draw.rect.top < view.list_text_rect.bottom) {
            IntersectRect(&clip, &clip, &view.list_text_rect);
            if (view.style >= 4) {
                int column_left = view.list_text_rect.left;
                for (int column_width : view.column_widths) {
                    if (column_width && draw.rect.left >= column_left && draw.rect.left < column_left + column_width) {
                        clip.right = std::min(clip.right, static_cast<LONG>(column_left + column_width));
                        break;
                    }
                    column_left += column_width;
                }
            }
        }
        struct LineDraw {
            Unicode::Renderer::UploadedText uploaded;
            Microsoft::WRL::ComPtr<IDirect3DTexture9> texture;
            float y;
        };
        std::vector<LineDraw> lines;
        Size retained_bytes = 0;
        U32 first = 0;
        for (U32 end : measured->line_ends) {
            auto line = slice(decoded.value, first, end);
            first = end;
            while (!line.text.empty() && (line.text.back() == L'\n' || line.text.back() == L'\r')) {
                line.text.pop_back();
            }
            for (auto& span : line.colors) {
                span.length = std::min(span.length, static_cast<U32>(line.text.size()) - std::min(span.start, static_cast<U32>(line.text.size())));
            }
            std::erase_if(line.colors, [](const auto& span) {
                return !span.length;
            });
            if (y >= clip.bottom) {
                break;
            }
            if (!line.text.empty()) {
                auto line_style = style;
                line_style.wrap = false;
                line_style.max_height = 256;
                const auto uploaded = rendering_.renderer.upload(line, line_style, view.device);
                if (!uploaded.texture || !uploaded.prepared) {
                    state_.rendering_available = false;
                    return false;
                }
                retained_bytes += uploaded.prepared->pixels.size();
                if (retained_bytes > Unicode::Renderer::cache_byte_limit) {
                    state_.rendering_available = false;
                    return false;
                }
                lines.push_back({uploaded, uploaded.texture, y});
            }
            y += style.line_height;
        }
        if (draw.sprite && FAILED(Client::flush_sprite(draw.sprite))) {
            state_.rendering_available = false;
            return true;
        }
        for (const auto& line : lines) {
            submitted = true;
            if (!rendering_.renderer.draw_screen(line.uploaded, view.device, x, line.y, clip, {}, nullptr)) {
                state_.rendering_available = false;
                return true;
            }
        }
        return true;
    } catch (...) {
        state_.rendering_available = false;
        return submitted;
    }
}

bool Feature::layout(Client::DialogLayout& layout) noexcept {
    if (!owns(binding_.owner)) {
        return false;
    }
    Client::DialogView view;
    void* font = nullptr;
    Unicode::TextStyle style;
    if (!Client::read_dialog_view(session_, binding_.owner, view) || !view.device || !Client::read_dialog_font(session_, view.gui, 0, font) ||
        !Client::read_dialog_style(session_, font, locale_, style) || !rendering_.claim_thread() || !rendering_.renderer.initialize()) {
        return false;
    }
    D3DVIEWPORT9 viewport{};
    if (FAILED(view.device->GetViewport(&viewport)) || viewport.Width < 200 || viewport.Height < 160) {
        return false;
    }
    const int max_width = std::min(4076, static_cast<int>(viewport.Width) - 40);
    const int max_height = static_cast<int>(viewport.Height) - 40;
    const auto measure = [&](const std::string& bytes, bool wrap, int& width, int& height) {
        width = height = 0;
        if (bytes.empty()) {
            return true;
        }
        auto decoded = Unicode::decode_text(bytes, 0xffffffff, 4095);
        style.wrap = wrap;
        style.max_width = static_cast<float>(max_width - 40);
        style.max_height = 4096;
        const auto result = rendering_.renderer.measure(decoded.value, style);
        if (!result) {
            return false;
        }
        width = static_cast<int>(std::ceil(result->advance_width));
        height = static_cast<int>(std::ceil(result->layout_height));
        return true;
    };
    int button1 = 0, button2 = 0, caption = 0, unused = 0;
    if (!measure(model_.request.button1, false, button1, unused) || !measure(model_.request.button2, false, button2, unused) ||
        !measure(model_.request.caption, false, caption, unused)) {
        return false;
    }
    layout.button_width = std::clamp(std::max(button1, button2) + 20, 100, std::max(100, (max_width - 30) / 2));
    int width = 0, height = 0;
    if (model_.request.style == 0 || model_.editing()) {
        if (!Client::read_dialog_style(session_, view.body_font, locale_, style) || !measure(model_.request.body, true, width, height)) {
            return false;
        }
        const int edit_height = model_.editing() ? view.edit_height : 0;
        layout.body_height = std::min(height, std::max(0, max_height - view.caption_height - view.button_height - edit_height - 25));
        layout.height = layout.body_height + view.caption_height + view.button_height + edit_height + 25;
        width += 40;
    } else {
        auto measure_row = [&](const std::vector<std::string>& row) {
            for (Size i = 0; i < row.size(); ++i) {
                int cell_width = 0, cell_height = 0;
                if (!measure(row[i], false, cell_width, cell_height)) {
                    return false;
                }
                layout.column_widths[i] = std::max(layout.column_widths[i], cell_width + 20);
            }
            return true;
        };
        int header_height = 0;
        if (!model_.headers.empty()) {
            if (!Client::read_dialog_style(session_, view.body_font, locale_, style) || !measure_row(model_.headers)) {
                return false;
            }
            header_height = static_cast<int>(style.line_height);
        }
        if (!Client::read_dialog_font(session_, view.gui, 1, font) || !Client::read_dialog_style(session_, font, locale_, style)) {
            return false;
        }
        for (const auto& row : model_.rows) {
            if (!measure_row(row)) {
                return false;
            }
        }
        for (int column : layout.column_widths) {
            width += column;
        }
        width = std::max(400, width + 40);
        layout.header_height = header_height;
        layout.height = std::min(
            max_height,
            std::clamp(static_cast<int>(model_.rows.size() * style.line_height), 200, 400) + header_height + view.caption_height + view.button_height + 15);
    }
    layout.width = std::clamp(std::max({width, caption + 30, layout.button_width * 2 + 30}), 1, max_width);
    layout.height = std::clamp(layout.height, 1, max_height);
    const int available = layout.width - 40;
    int total = 0;
    for (int column : layout.column_widths) {
        total += column;
    }
    if (total > available) {
        for (auto& column : layout.column_widths) {
            column = column * available / total;
        }
    }
    return true;
}

bool Feature::copy_input_selection(HWND window) noexcept {
    if (model_.password()) {
        return false;
    }
    const auto& buffer = state_.buffer;
    const auto start = std::min(buffer.caret(), buffer.anchor());
    const auto length = std::max(buffer.caret(), buffer.anchor()) - start;
    return Client::write_clipboard_text(window, std::wstring_view(buffer.text()).substr(start, length));
}

void Feature::observe_key(WPARAM message, const KBDLLHOOKSTRUCT& key) noexcept {
    if (input_active() && edit_focused() && state_.phase == Phase::editing && GetForegroundWindow() == window_.window) {
        auto& input = state_;
        const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
        unsigned modifier = 0;
        switch (key.vkCode) {
        case VK_LCONTROL:
            modifier = 1;
            break;
        case VK_RCONTROL:
            modifier = 2;
            break;
        case VK_CONTROL:
            modifier = 4;
            break;
        case VK_LMENU:
            modifier = 8;
            break;
        case VK_RMENU:
            modifier = 16;
            break;
        case VK_MENU:
            modifier = 32;
            break;
        }
        if (modifier) {
            if (down) {
                input.modifiers |= modifier;
            } else {
                input.modifiers &= ~modifier;
            }
        }
        if (!down) {
            return;
        }
        const bool injected = (key.flags & LLKHF_INJECTED) != 0;
        const bool plain_key = (key.vkCode >= '0' && key.vkCode <= 'Z') || key.vkCode == VK_SPACE || key.vkCode == VK_RETURN || key.vkCode == VK_ESCAPE ||
            (key.vkCode >= VK_PRIOR && key.vkCode <= VK_DELETE);

        if (!injected || (plain_key && input.modifiers == 0)) {
            input.buffer.finish_edit();
            input.injected_backspace = false;
            input.hardware_backspace = !injected && key.vkCode == VK_BACK;
            input.replacement_pending = false;
        }
        if (injected && key.vkCode == VK_BACK) {
            input.injected_backspace = true;
            input.hardware_backspace = false;
        }
    }
}

void Feature::input_error(const char* message) noexcept {
    auto& input = state_;
    try {
        const auto now = GetTickCount64();
        if (input.error != message || now >= input.error_until) {
            Logger::write(Logger::Level::warning, "Dialog", message);
            MessageBeep(MB_ICONWARNING);
        }
        input.error = message;
        input.error_until = now + 4000;
    } catch (...) {
        Logger::write(Logger::Level::error, "Dialog", "Unable to publish input error, draft retained.");
    }
}

void Feature::block_input(const char* reason) noexcept {
    auto& input = state_;
    input.phase = Phase::blocked;
    if (input.composing && window_.window) {
        if (const auto context = ImmGetContext(window_.window)) {
            ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
            ImmReleaseContext(window_.window, context);
        }
    }
    input.buffer.cancel_edit();
    input.replacement_pending = false;
    input.composing = false;
    input.composition.clear();
    input.high_surrogate = 0;
    input.dragging = false;
    input.rendering_available = false;
    input.layout.reset();
    if (window_.window && GetCapture() == window_.window) {
        ReleaseCapture();
    }
    if (input.keyboard_hook) {
        Client::stop_keyboard_observer(session_, Client::TextInputOwner::dialog);
        input.keyboard_hook = nullptr;
    }
    input_error(reason);
}

bool Feature::replace_input(std::wstring_view text) noexcept {
    auto& input = state_;
    const auto result = input.buffer.replace(text);
    if (result != Unicode::TextStatus::ready) {
        project_input();
        input_error(
            result == Unicode::TextStatus::too_long ? "Input limit is 128 UTF-8 bytes, edit rejected." :
                                                      "Invalid Unicode or single-line edit, draft retained.");
        return false;
    }
    input.high_surrogate = 0;
    return project_input();
}

void Feature::input_character(U32 character) noexcept {
    auto& input = state_;
    if (character == VK_BACK) {
        input.high_surrogate = 0;
        if (input.injected_backspace || !input.hardware_backspace) {
            if (!input.replacement_pending) {
                input.buffer.finish_edit();
            }
            input.replacement_pending = true;
            if (input.buffer.begin_edit() != Unicode::TextStatus::ready) {
                input_error("Input replacement checkpoint unavailable, draft retained.");
                return;
            }
        }
        input.buffer.erase(true);
        project_input();
        return;
    }
    if (character < 0x20 || character == 0x7f) {
        return;
    }
    input.replacement_pending = false;
    if (character > 0x10ffff) {
        input_error("Invalid Unicode scalar, edit rejected.");
        return;
    }
    if (character > 0xffff) {
        const wchar_t pair[] = {static_cast<wchar_t>(0xd800 + ((character - 0x10000) >> 10)), static_cast<wchar_t>(0xdc00 + ((character - 0x10000) & 0x3ff))};
        replace_input({pair, 2});
        return;
    }
    const auto unit = static_cast<wchar_t>(character);
    if (unit >= 0xd800 && unit <= 0xdbff) {
        input.high_surrogate = unit;
        return;
    }
    if (unit >= 0xdc00 && unit <= 0xdfff) {
        const wchar_t pair[] = {input.high_surrogate, unit};
        input.high_surrogate = 0;
        if (pair[0]) {
            replace_input({pair, 2});
        } else {
            input_error("Unpaired Unicode surrogate, edit rejected.");
        }
        return;
    }
    if (input.high_surrogate) {
        input.high_surrogate = 0;
        input_error("Unpaired Unicode surrogate, edit rejected.");
    }
    replace_input({&unit, 1});
}

void Feature::input_ime_composition(HWND window, LPARAM flags) {
    auto& input = state_;
    const HIMC context = ImmGetContext(window);
    if (!context) {
        input_error("IME context unavailable, draft retained.");
        return;
    }

    const Common::ScopeExit release_context([window, context]() noexcept {
        ImmReleaseContext(window, context);
    });

    if (flags & GCS_RESULTSTR) {
        std::wstring result;
        if (Client::read_ime_string(context, GCS_RESULTSTR, result)) {
            replace_input(result);
        } else {
            input_error("Invalid IME result size, draft retained.");
        }
        input.composition.clear();
        input.block_enter |= (GetKeyState(VK_RETURN) & 0x8000) != 0;
    }

    if (flags & GCS_COMPSTR) {
        std::wstring preedit;
        if (Client::read_ime_string(context, GCS_COMPSTR, preedit) &&
            Unicode::encode_text(preedit, Unicode::max_input_bytes).status == Unicode::TextStatus::ready) {
            input.composition = std::move(preedit);
            const LONG cursor = ImmGetCompositionStringW(context, GCS_CURSORPOS, nullptr, 0);
            input.composition_caret = cursor < 0 ? 0 : std::min(static_cast<Size>(cursor), input.composition.size());
        } else {
            input_error("Invalid IME composition, draft retained.");
        }
    }
    input.layout.reset();
}

bool Feature::handle_input_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam, LRESULT& result) {
    auto& input = state_;
    if (!input_active() || !edit_focused()) {
        return false;
    }
    if (input.phase == Phase::editing && !Client::owns_input_window(window_)) {
        chain_error();
    }
    if (input.phase != Phase::editing) {
        result = 0;
        if ((message == WM_KEYUP || message == WM_CHAR) && wparam == VK_ESCAPE) {
            Client::close_dialog(binding_.owner, 0);
            return true;
        }
        if (message == WM_KEYUP && wparam == VK_RETURN) {
            submit_input(binding_.owner);
            return true;
        }
        if (message == WM_UNICHAR && wparam == UNICODE_NOCHAR) {
            result = TRUE;
        }
        // Keep the retained draft read-only, never let the native edit consume
        // text/recall events while Unicode capture or projection is unavailable
        return message == WM_CHAR || message == WM_UNICHAR || message == WM_IME_CHAR || message == WM_IME_STARTCOMPOSITION || message == WM_IME_COMPOSITION ||
            message == WM_IME_ENDCOMPOSITION || message == WM_PASTE || message == WM_CUT || message == WM_CLEAR || message == WM_KEYDOWN || message == WM_KEYUP;
    }
    if (message == WM_UNICHAR && wparam == UNICODE_NOCHAR) {
        result = TRUE;
        return true;
    }
    result = 0;
    const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    switch (message) {
    case WM_CHAR:
    case WM_UNICHAR:
        if (message == WM_UNICHAR && wparam >= 0xd800 && wparam <= 0xdfff) {
            input.high_surrogate = 0;
            input_error("Invalid Unicode scalar, edit rejected.");
            return true;
        }
        if (message == WM_CHAR && wparam == VK_ESCAPE) {
            Client::close_dialog(binding_.owner, 0);
            return true;
        }
        input_character(static_cast<U32>(wparam));
        return true;
    case WM_IME_CHAR:
        // GCS_RESULTSTR is committed once, never call DefWindowProc for it
        return true;
    case WM_IME_STARTCOMPOSITION:
        input.buffer.finish_edit();
        input.composing = true;
        input.high_surrogate = 0;
        input.composition.clear();
        return true;
    case WM_IME_COMPOSITION:
        input_ime_composition(window, lparam);
        return true;
    case WM_IME_ENDCOMPOSITION:
        input.composing = false;
        input.composition.clear();
        input.layout.reset();
        return true;
    case WM_IME_SETCONTEXT:
        // Use the system Unicode candidate UI rather than the ANSI DXUT buffers
        result = DefWindowProcW(window, message, wparam, lparam & ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW));
        return true;
    case WM_IME_NOTIFY:
        result = DefWindowProcW(window, message, wparam, lparam);
        return true;
    case WM_PASTE: {
        if (!input.replacement_pending) {
            input.buffer.finish_edit();
        }
        std::wstring text;
        if (!Client::read_clipboard_text(window, byte_limit, text)) {
            input.buffer.cancel_edit();
            project_input();
            input_error("Unicode clipboard unavailable or exceeds the 128-byte input limit, paste rejected.");
        } else {
            replace_input(text);
        }
        input.buffer.finish_edit();
        input.replacement_pending = false;
        input.injected_backspace = false;
        return true;
    }
    case WM_COPY:
        input.buffer.finish_edit();
        copy_input_selection(window);
        return true;
    case WM_CUT:
        input.buffer.finish_edit();
        if (copy_input_selection(window)) {
            replace_input({});
        }
        return true;
    case WM_KEYDOWN:
        if (wparam == VK_TAB) {
            input.buffer.finish_edit();
            return false;
        }
        if (input.composing) {
            input.block_enter |= wparam == VK_RETURN;
            // The IME consumes composition keys before dispatching to this proc
            return true;
        }
        switch (wparam) {
        case VK_RETURN:
            return true;
        case VK_ESCAPE:
            return true;
        case VK_LEFT:
        case VK_RIGHT:
            input.buffer.move(wparam == VK_LEFT, shift, control);
            break;
        case VK_HOME:
        case VK_END: {
            const auto caret = wparam == VK_HOME ? 0 : input.buffer.text().size();
            input.buffer.select(caret, shift ? input.buffer.anchor() : caret);
            break;
        }
        case VK_DELETE:
            if (shift) {
                if (copy_input_selection(window)) {
                    replace_input({});
                }
            } else {
                input.buffer.erase(false);
            }
            break;
        case VK_UP:
        case VK_DOWN:
            return true;
        case 'A':
            if (!control) {
                return false;
            }
            input.buffer.finish_edit();
            input.buffer.select(input.buffer.text().size(), 0);
            break;
        case 'V':
            if (!control) {
                return false;
            }
            return handle_input_message(window, WM_PASTE, 0, 0, result);
        case 'C':
        case 'X':
            if (!control) {
                return false;
            }
            return handle_input_message(window, wparam == 'C' ? WM_COPY : WM_CUT, 0, 0, result);
        case VK_INSERT:
            if (shift) {
                return handle_input_message(window, WM_PASTE, 0, 0, result);
            }
            if (control) {
                return handle_input_message(window, WM_COPY, 0, 0, result);
            }
            return true;
        case VK_BACK:
            return true;
        default:
            return false;
        }
        input.high_surrogate = 0;
        project_input();
        return true;
    case WM_KEYUP:
        if (wparam == VK_RETURN) {
            if (!input.composing && !input.block_enter) {
                submit_input(binding_.owner);
            }
            input.block_enter = false;
            return true;
        }
        return false;
    case WM_LBUTTONDOWN:
        input.buffer.finish_edit();
        if (PtInRect(&input.clip, POINT{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)})) {
            input.dragging = true;
            SetCapture(window);
            input_click(lparam, shift);
            return true;
        }
        return false;
    case WM_MOUSEMOVE:
        if (input.dragging) {
            input_click(lparam, true);
            return true;
        }
        return false;
    case WM_LBUTTONUP:
        if (input.dragging) {
            input.dragging = false;
            ReleaseCapture();
            return true;
        }
        return false;
    case WM_KILLFOCUS:
    case WM_CANCELMODE:
        input.high_surrogate = 0;
        input.dragging = false;
        if (GetCapture() == window) {
            ReleaseCapture();
        }
        return false;
    default:
        return false;
    }
}

void Feature::input_click(LPARAM position, bool extend) noexcept {
    auto& input = state_;
    if (!input.layout || input.composing) {
        return;
    }

    Unicode::PreparedText::Hit hit;

    if (input.layout->hit_point(
            static_cast<float>(GET_X_LPARAM(position)) - input.origin_x, static_cast<float>(GET_Y_LPARAM(position)) - input.origin_y, hit)) {
        auto caret = static_cast<Size>(hit.position + (hit.trailing ? hit.length : 0));
        if (model_.password() && !input.display_positions.empty()) {
            caret = input.display_positions[std::min(caret, input.display_positions.size() - 1)];
        }
        input.buffer.select(caret, extend ? input.buffer.anchor() : caret);
        project_input();
    }
}

Unicode::StyledText Feature::input_display_text(Size& caret) {
    const auto& input = state_;
    Unicode::StyledText text;
    text.text = input.buffer.text();
    caret = input.buffer.caret();

    if (input.composing) {
        const auto first = std::min(input.buffer.caret(), input.buffer.anchor());
        const auto last = std::max(input.buffer.caret(), input.buffer.anchor());
        text.text.replace(first, last - first, input.composition);
        caret = first + input.composition_caret;
    }

    state_.display_positions.clear();
    if (model_.password()) {
        auto source = std::move(text.text);
        text.text.clear();
        for (Size i = 0; i < source.size();) {
            state_.display_positions.push_back(i);
            const auto unit = source[i++];
            if (unit >= 0xd800 && unit <= 0xdbff && i < source.size()) {
                ++i;
            }
            text.text.push_back(L'*');
        }
        state_.display_positions.push_back(source.size());
        caret = static_cast<Size>(std::lower_bound(state_.display_positions.begin(), state_.display_positions.end(), caret) - state_.display_positions.begin());
    }
    text.colors.push_back({0, static_cast<U32>(text.text.size()), 0xffffffff});
    return text;
}

bool Feature::draw_input(void* edit, IDirect3DDevice9* device, float elapsed) {
    auto& input = state_;
    if (rendering_.device_is_lost.load(std::memory_order_acquire) || !rendering_.claim_thread() || !rendering_.renderer.initialize()) {
        return false;
    }

    Client::InputRenderContext context;

    if (!Client::read_input_render_context(session_, edit, locale_, context)) {
        return false;
    }

    if (!Client::input_sprite_matches(context.sprite, device)) {
        return false;
    }

    Size caret_position = 0;
    auto text = input_display_text(caret_position);

    // A zero-width space supplies a caret layout for an empty draft
    if (text.text.empty()) {
        text.text = L"\u200b";
        text.colors.front().length = 1;
    }
    const auto uploaded = rendering_.renderer.upload(text, context.style, device);
    Unicode::PreparedText::Hit caret;

    if (!uploaded.texture || !uploaded.prepared || !uploaded.prepared->hit_position(static_cast<U32>(caret_position), caret)) {
        return false;
    }

    const auto& clip = context.text_rect;
    const float width = static_cast<float>(clip.right - clip.left);

    if (caret.x - input.scroll_x > width - 2) {
        input.scroll_x = caret.x - width + 2;
    } else if (caret.x < input.scroll_x) {
        input.scroll_x = caret.x;
    }

    input.scroll_x = std::max(0.0f, input.scroll_x);
    input.origin_x = static_cast<float>(clip.left) - input.scroll_x;
    input.origin_y = static_cast<float>(clip.top);
    input.clip = clip;
    input.layout = uploaded.prepared;

    std::vector<RECT> selected;
    auto first = std::min(input.buffer.caret(), input.buffer.anchor());
    auto last = std::max(input.buffer.caret(), input.buffer.anchor());
    if (model_.password()) {
        first = static_cast<Size>(std::lower_bound(input.display_positions.begin(), input.display_positions.end(), first) - input.display_positions.begin());
        last = static_cast<Size>(std::lower_bound(input.display_positions.begin(), input.display_positions.end(), last) - input.display_positions.begin());
    }
    std::vector<Unicode::PreparedText::Hit> selection_hits;

    if (edit_focused() && !input.composing && last != first) {
        if (!input.layout->hit_range(static_cast<U32>(first), static_cast<U32>(last - first), selection_hits)) {
            return false;
        }
        for (const auto& hit : selection_hits) {
            const LONG left = static_cast<LONG>(input.origin_x + hit.x);
            const LONG top = static_cast<LONG>(input.origin_y + hit.y);
            selected.push_back({left, top, left + static_cast<LONG>(hit.width), top + static_cast<LONG>(hit.height)});
        }
    }

    const LONG caret_x = static_cast<LONG>(input.origin_x + caret.x);
    const LONG caret_y = static_cast<LONG>(input.origin_y + caret.y);
    RECT caret_rect{caret_x, caret_y, caret_x + 1, caret_y + static_cast<LONG>(caret.height)};

    Client::InputFrame frame{edit, context};
    const auto frame_result = frame.draw(device, elapsed);

    if (frame_result == Client::InputFrameResult::unavailable) {
        return false;
    }

    if (frame_result == Client::InputFrameResult::failed) {
        input_error("Input frame submission unavailable, draft retained.");
        return true;
    }

    input.rendering_available = rendering_.renderer.draw_screen(
        uploaded, device, input.origin_x, input.origin_y, clip, selected, edit_focused() && (GetTickCount64() / 500) % 2 == 0 ? &caret_rect : nullptr);

    if (!input.rendering_available) {
        input_error("Unicode input drawing unavailable, draft retained.");
    } else if (input.phase == Phase::editing) {
        static Logger::OnceNotice rendered;
        rendered.write(Logger::Level::info, "Dialog", "Unicode input rendered with shared DirectWrite caret and hit testing.");
    }

    if (const auto context_handle = window_.window ? ImmGetContext(window_.window) : nullptr) {
        CANDIDATEFORM candidate{0, CFS_EXCLUDE, {caret_x, caret_y + static_cast<LONG>(caret.height)}, caret_rect};
        ImmSetCandidateWindow(context_handle, &candidate);
        COMPOSITIONFORM composition{CFS_POINT, {caret_x, caret_y}, clip};
        ImmSetCompositionWindow(context_handle, &composition);
        ImmReleaseContext(window_.window, context_handle);
    }

    if (!input.error.empty() && (input.phase == Phase::blocked || GetTickCount64() < input.error_until)) {
        auto status = Unicode::decode_text(input.error, 0xffffcc66, 512);
        auto style = context.style;
        style.hit_testing = false;
        style.font_size = 14;
        style.max_width = static_cast<float>(clip.right - clip.left);
        style.max_height = 30;
        const auto status_draw = rendering_.renderer.upload(status.value, style, device);
        const RECT status_clip{clip.left, clip.bottom, clip.right, clip.bottom + 30};
        rendering_.renderer.draw_screen(status_draw, device, static_cast<float>(clip.left), static_cast<float>(clip.bottom), status_clip, {}, nullptr);
    }
    input.rendering_available &= input.phase == Phase::editing;
    return true;
}

bool Feature::message(HWND window, UINT message, WPARAM wparam, LPARAM lparam, LRESULT& result) noexcept {
    try {
        return handle_input_message(window, message, wparam, lparam, result);
    } catch (...) {
        if (input_active()) {
            state_.buffer.cancel_edit();
            state_.replacement_pending = false;
            project_input();
            input_error("Unicode input operation failed, draft retained.");
            result = 0;
            return true;
        }
        return false;
    }
}

bool Feature::input_active() noexcept {
    Client::DialogView view;
    return owns(binding_.owner) && model_.editing() && window_.thread_id.load(std::memory_order_acquire) == GetCurrentThreadId() &&
        Client::read_dialog_view(session_, binding_.owner, view) && view.active && !view.obscured;
}
bool Feature::edit_focused() const noexcept {
    return Client::dialog_edit_focused(binding_.edit);
}
bool Feature::project_input() noexcept {
    if (state_.phase == Phase::closed || state_.phase == Phase::blocked || !state_.keyboard_hook || !Client::owns_input_window(window_)) {
        return false;
    }
    if (!Client::project_input(session_, binding_, state_.buffer.text(), state_.buffer.caret(), state_.buffer.anchor())) {
        block_input("Dialog draft projection failed, reply blocked.");
        return false;
    }
    state_.layout.reset();
    return true;
}
void Feature::submit_input(void* owner) {
    if (owns(owner)) {
        Client::close_dialog(owner, 1);
    }
}
void Feature::chain_error() noexcept {
    if (owns(binding_.owner) && model_.editing()) {
        block_input("Dialog input chain changed, Unicode draft retained.");
    }
}
void Feature::destroyed() noexcept {
    // Window teardown does not guarantee that the borrowed controls still live.
    binding_.edit = nullptr;
    hidden(binding_.owner);
}
bool Feature::render(void* edit, IDirect3DDevice9* device, float elapsed) noexcept {
    if (!owns(binding_.owner) || !model_.editing()) {
        return false;
    }
    Client::DialogView view;
    if (!Client::read_dialog_view(session_, binding_.owner, view) || edit != view.edit) {
        return false;
    }
    try {
        if (edit != binding_.edit) {
            binding_.edit = edit;
            state_.rendering_available = false;
            if (!project_input()) {
                return true;
            }
        }
        if (!Client::owns_input_window(window_)) {
            chain_error();
        }
        if (draw_input(edit, device, elapsed)) {
            return true;
        }
    } catch (...) {
    }
    state_.rendering_available = false;
    return true;
}

} // namespace SAVi::UnicodeDialog
