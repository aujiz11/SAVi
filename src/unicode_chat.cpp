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

#include "unicode_chat.hpp"
#include "common/types.hpp"
#include <algorithm>
#include <ctime>
#include <cstdio>
#include <cstring>

namespace SAVi::UnicodeChat {
using namespace Client;
static constexpr LONG chat_left_px = 45;
static constexpr DWORD chat_side_margins_px = 90;

bool configure_chat_layout(const D3DVIEWPORT9& viewport, Unicode::TextStyle& style) noexcept {
    if (viewport.X != 0 || viewport.Y != 0 || viewport.Width <= chat_side_margins_px || viewport.Height == 0) {
        return false;
    }

    // Leave room for shadow and rounding within the renderer's 4096 px raster bound
    constexpr DWORD max_layout_width_px = 4076;
    style.max_width = static_cast<float>(std::min(viewport.Width - chat_side_margins_px, max_layout_width_px));
    return true;
}

static void reset_chat_history(
    ChatHistory& history, void* native_owner, const Client::ChatSnapshot& native_snapshot, Logger::OnceNotice& reset_notice) {
    const auto unicode_message_count =
        std::count_if(history.captured_messages.begin(), history.captured_messages.end(), [](const CapturedChatMessage& message) {
            return message.logical_text.has_value();
        });
    if (unicode_message_count != 0) {
        char diagnostic[192]{};
        std::snprintf(
            diagnostic,
            sizeof(diagnostic),
            "Native chat history changed, %zu owned Unicode message associations discarded.",
            static_cast<Size>(unicode_message_count));
        
        reset_notice.write(Logger::Level::warning, "Chat", diagnostic);
    }
    history.native_owner = native_owner;
    history.native_snapshot = native_snapshot;
    history.captured_messages.clear();
    history.native_row_count = native_snapshot.size();

    for (const auto& row : native_snapshot) 
    {
        history.captured_messages.push_back({{row}, {}});
    }
}

void append_captured_message(ChatHistory& history, CapturedChatMessage message, const Client::ChatSnapshot& after) {
    history.native_row_count += message.native_rows.size();
    history.captured_messages.push_back(std::move(message));
   
    while (history.native_row_count > after.size()) 
    {
        auto& oldest = history.captured_messages.front();
        oldest.native_rows.erase(oldest.native_rows.begin());

        --history.native_row_count;
        if (oldest.native_rows.empty()) 
        {
            history.captured_messages.pop_front();
        }
    }

    history.native_snapshot = after;
}

bool matches_native_chat_insertion(
    const Client::ChatSnapshot& native_before,
    const Client::ChatSnapshot& native_after,
    const ChatInsertionMetadata& insertion,
    std::string_view text_bytes,
    std::string_view prefix_bytes) {

    bool insertion_matches = true;
    for (Size i = 0; i < native_after.size() - insertion.native_row_count; ++i) {
        insertion_matches &= chat_rows_match(native_after[i], native_before[i + insertion.native_row_count]);
    }

    for (Size i = native_after.size() - insertion.native_row_count; i < native_after.size(); ++i) {
        insertion_matches &= native_after[i].type() == insertion.entry_type && native_after[i].text_color() == insertion.text_color &&
            native_after[i].prefix_color() == insertion.prefix_color;
    }

    std::string_view first_text_bytes, last_text_bytes;
    const auto& first_inserted_row = native_after[native_after.size() - insertion.native_row_count];
    const auto& last_inserted_row = native_after.back();
    insertion_matches &= Client::view_chat_row_text(first_inserted_row, first_text_bytes) && Client::view_chat_row_text(last_inserted_row, last_text_bytes);
    
    if (insertion.native_row_count == 1) {
        insertion_matches &= first_text_bytes == text_bytes.substr(0, chat_text_byte_limit);
    } else {
        Size split_byte_index = native_chat_split_byte;
        while (split_byte_index && text_bytes[split_byte_index] != ' ') {
            --split_byte_index;
        }

        const bool uses_hard_split = native_chat_split_byte - split_byte_index > native_split_space_tolerance;
        
        if (uses_hard_split) {
            split_byte_index = native_chat_split_byte;
        }
        
        insertion_matches &= first_text_bytes == text_bytes.substr(0, split_byte_index) &&
            last_text_bytes == text_bytes.substr(split_byte_index + (uses_hard_split ? 0 : 1)) && last_inserted_row.prefix()[0] == 0;
    }

    std::string_view stored_prefix;
    insertion_matches &= view_chat_prefix(first_inserted_row, stored_prefix) && stored_prefix == (insertion.has_prefix ? std::string(prefix_bytes) + ":" : "");
    return insertion_matches;
}

static bool is_supported_chat_entry(int entry_type) noexcept {
    return entry_type == 2 || entry_type == 4 || entry_type == 8;
}

// Capture, layout and submission
bool Feature::capture_chat_input(void* native_chat, const char* input_text, const char* input_prefix, ChatCapture& capture) noexcept {
    
    const bool snapshot_read = Client::read_chat_history(native_chat, capture.before);
    
    try {
        const bool prefix_read = !input_prefix || Client::copy_chat_prefix(input_prefix, capture.prefix_copy, capture.prefix_bytes);
        if (!snapshot_read || !prefix_read) {
            return false;
        }

        if (!is_supported_chat_entry(capture.insertion.entry_type)) {
            return false;
        }

        if (!Client::copy_chat_text(input_text, capture.text_copy, capture.text_bytes)) {
            return false;
        }

        capture.insertion.native_row_count = capture.insertion.entry_type == 2 && capture.text_bytes.size() > native_chat_split_byte ? 2 : 1;
        auto decoded_text = Unicode::decode_text(capture.text_bytes, capture.insertion.text_color | 0xff000000, chat_capture_byte_limit);
        const auto decoded_prefix = Unicode::decode_text(capture.prefix_bytes, capture.insertion.prefix_color | 0xff000000, chat_prefix_byte_limit);
        
        if (decoded_text.status != Unicode::TextStatus::ready || decoded_prefix.status != Unicode::TextStatus::ready) 
        {
            diagnostics_.invalid_chat.write(Logger::Level::warning, "Chat", "Unsupported chat bytes, using native text (further notices suppressed).");
            return true;
        }

        if (decoded_text.value.has_non_ascii || decoded_prefix.value.has_non_ascii || capture.text_bytes.size() > chat_text_byte_limit) 
        {
            capture.logical_text = std::move(decoded_text.value);
        }

        return true;
    } catch (...) {
        diagnostics_.chat_capture.write(Logger::Level::error, "Chat", "Exception during pre-insertion capture, native insertion continues.");
        return false;
    }
}

void Feature::add(const Client::ChatInsertion& insertion) noexcept {
    auto* native_chat = insertion.owner;
    const auto entry_type = insertion.entry_type;
    const auto* input_text = insertion.text;
    const auto* input_prefix = insertion.prefix;
    const auto text_color = insertion.text_color;
    const auto prefix_color = insertion.prefix_color;
    ChatCapture capture{{entry_type, text_color, prefix_color, input_prefix != nullptr, 1}};
    bool capture_is_valid = false;
    
    if (rendering_.claim_thread()) 
    {
        capture_is_valid = capture_chat_input(native_chat, input_text, input_prefix, capture);
    }

    Client::insert_chat(insertion);
    if (!capture_is_valid) 
    {
        return;
    }

    try {
        Client::ChatSnapshot native_after{};
        if (!Client::read_chat_history(native_chat, native_after)) 
        {
            return;
        }

        auto& history = history_;
        if (history.native_owner != native_chat || !chat_history_matches(history.native_snapshot, capture.before)) 
        {
            reset_chat_history(history_, native_chat, capture.before, diagnostics_.history_reset);
        }

        if (!matches_native_chat_insertion(capture.before, native_after, capture.insertion, capture.text_bytes, capture.prefix_bytes)) 
        {
            diagnostics_.chat_association.write(
                Logger::Level::warning,
                "Chat",
                "Native insertion differs from the verified split/history contract, associations "
                "reset.");
            reset_chat_history(history_, native_chat, native_after, diagnostics_.history_reset);
            return;
        }

        CapturedChatMessage message;
        message.native_rows.assign(native_after.end() - capture.insertion.native_row_count, native_after.end());
        message.first_row_header = message.native_rows.front();
        message.logical_text = std::move(capture.logical_text);
        append_captured_message(history, std::move(message), native_after);
    } catch (...) {
        diagnostics_.chat_capture.write(Logger::Level::error, "Chat", "Exception while associating native chat rows, associations invalidated.");
        history_.native_owner = nullptr;
    }
}

std::string format_chat_timestamp(const Client::ChatRow& row, bool timestamps_enabled) {
    if (!timestamps_enabled || (row.type() == 2 && row.prefix()[0] == 0)) 
    {
        return {};
    }

    const __time32_t unix_timestamp = row.timestamp();
    tm local_time{};

    if (_localtime32_s(&local_time, &unix_timestamp) != 0) 
    {
        return {};
    }

    char timestamp_text[16]{};
    return std::strftime(timestamp_text, sizeof(timestamp_text), "[%H:%M:%S]", &local_time) ? timestamp_text : "";
}

void append_styled_text(Unicode::StyledText& destination, const Unicode::StyledText& source) {
    const auto start = static_cast<U32>(destination.text.size());
    destination.text += source.text;
    for (const auto& span : source.colors) 
    {
        destination.colors.push_back({start + span.start, span.length, span.argb});
    }
    destination.has_non_ascii |= source.has_non_ascii;
}

Unicode::StyledText slice_styled_text(const Unicode::StyledText& text, U32 start, U32 end) {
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

std::optional<Unicode::StyledText> compose_chat_message(const CapturedChatMessage& message, bool timestamps_enabled) {
    const auto& first_row = message.first_row_header;
    std::string_view prefix_bytes;
    if (!view_chat_prefix(first_row, prefix_bytes)) {
        return {};
    }
    const auto decoded_prefix = Unicode::decode_text(prefix_bytes, first_row.prefix_color() | 0xff000000, 27);
    if (decoded_prefix.status != Unicode::TextStatus::ready) {
        return {};
    }

    Unicode::StyledText combined_text;
    const auto timestamp_text = format_chat_timestamp(first_row, timestamps_enabled);
    if (!timestamp_text.empty()) {
        append_styled_text(combined_text, Unicode::decode_text(timestamp_text + " ", first_row.text_color() | 0xff000000, 64).value);
    }
    if (!prefix_bytes.empty()) {
        append_styled_text(combined_text, decoded_prefix.value);
        append_styled_text(combined_text, Unicode::decode_text(" ", first_row.text_color() | 0xff000000, 1).value);
    }
    append_styled_text(combined_text, *message.logical_text);
    return combined_text;
}

std::deque<Feature::VisualChatRow> Feature::build_visual_chat_rows(bool timestamps_enabled, Unicode::TextStyle style) {
    std::deque<VisualChatRow> visual_rows;
    auto append_visual_row = [&](VisualChatRow row) {
        visual_rows.push_back(std::move(row));
        if (visual_rows.size() > native_chat_row_limit) {
            visual_rows.pop_front();
        }
    };
    const auto append_native_message = [&](const CapturedChatMessage& message) {
        for (const auto& row : message.native_rows) {
            append_visual_row({row, {}});
        }
    };
    style.wrap = true;
    for (auto& message : history_.captured_messages) {
        if (!message.logical_text) {
            append_native_message(message);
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
            diagnostics_.chat_layout.write(Logger::Level::warning, "Chat", "Message prefix unavailable, complete native chat retained.");
            return {};
        }
        const auto prepared_layout = rendering_.renderer.prepare(*combined_text, style);
        if (!prepared_layout) {
            diagnostics_.chat_layout.write(
                Logger::Level::warning, "Chat", "Message layout unavailable, only this message uses native rows, Unicode history retained.");
            append_native_message(message);
            continue;
        }
        message.cached_wrap_style.reset();
        message.wrapped_lines.clear();
        U32 line_start = 0;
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

bool Feature::prepare_native_chat_row(const ChatViewport& viewport, const Client::ChatRow& native_row, PreparedChatRow& prepared_row) {
    std::string_view prefix_bytes, text_bytes;
    if (!Client::view_chat_prefix(native_row, prefix_bytes) || !Client::view_chat_row_text(native_row, text_bytes)) {
        return false;
    }

    prepared_row.timestamp_text = format_chat_timestamp(native_row, viewport.timestamps_enabled);
    
    if (prefix_bytes.empty()) {
        return true;
    }

    return Client::measure_chat_prefix(viewport, native_row, prepared_row.prefix_width_px);
}
bool Feature::prepare_visible_chat_rows(
    const ChatViewport& viewport,
    std::deque<VisualChatRow>& visual_rows,
    const Unicode::TextStyle& style,
    IDirect3DDevice9* device,
    std::vector<PreparedChatRow>& prepared_rows) {
    prepared_rows.reserve(viewport.visible_row_count);
    Size retained_texture_bytes = 0;

    for (DWORD visible_index = 0; visible_index < viewport.visible_row_count; ++visible_index) 
    {
        auto& visual_row = visual_rows[viewport.first_visible_row + visible_index];
        PreparedChatRow prepared_row{&visual_row};
        if (visual_row.unicode_text && !visual_row.unicode_text->text.empty()) 
        {
            prepared_row.uploaded_text = rendering_.renderer.upload(*visual_row.unicode_text, style, device);
            if (!prepared_row.uploaded_text.texture) 
            {
                return false;
            }

            retained_texture_bytes += prepared_row.uploaded_text.prepared->pixels.size();
            if (retained_texture_bytes > Unicode::Renderer::cache_byte_limit) 
            {
                return false;
            }

            prepared_row.retained_texture = prepared_row.uploaded_text.texture;

        } 
        else if (!visual_row.unicode_text && is_supported_chat_entry(visual_row.native_row.type())) 
        {
            if (!prepare_native_chat_row(viewport, visual_row.native_row, prepared_row)) 
            {
                return false;
            }
        }
        prepared_rows.push_back(std::move(prepared_row));
    }
    return true;
}

Client::DrawResult Feature::submit_visible_chat_rows(void* native_chat, const ChatViewport& viewport, std::vector<PreparedChatRow>& prepared_rows) {
    for (Size visible_index = 0; visible_index < prepared_rows.size(); ++visible_index) {
        auto& prepared_row = prepared_rows[visible_index];
        const LONG row_top_px = 10 + static_cast<LONG>(visible_index) * (viewport.line_height_px + 1);
        RECT row_rect{chat_left_px, row_top_px, 550, visible_index == 0 ? 110 : row_top_px + viewport.line_height_px + 1};
        
        if (prepared_row.uploaded_text.texture) 
        {
            const HRESULT submitted = Client::draw_sprite(
                viewport.sprite,
                prepared_row.uploaded_text.texture,
                static_cast<float>(chat_left_px) + prepared_row.uploaded_text.prepared->origin_x,
                static_cast<float>(row_top_px) + prepared_row.uploaded_text.prepared->origin_y);
            
            if (FAILED(submitted)) 
            {
                if (!submission_failed_) 
                {
                    submission_failed_ = true;
                    Logger::write_code(
                        Logger::Level::error, "Chat", "Chat sprite submission failed, awaiting native redraw/reset", static_cast<U32>(submitted));
                }
                return Client::DrawResult::suppress_native_draw;
            }
            continue;
        }
        if (prepared_row.visual_row->unicode_text) 
        {
            continue;
        }

        const auto& native_row = prepared_row.visual_row->native_row;
        if (!is_supported_chat_entry(native_row.type())) 
        {
            continue;
        }

        Client::draw_native_chat_row(native_chat, viewport, native_row, prepared_row.timestamp_text, prepared_row.prefix_width_px, row_rect);
    }

    if (submission_failed_) 
    {
        submission_failed_ = false;
        Logger::write(Logger::Level::info, "Chat", "Chat sprite submission recovered.");
    }

    const LONG window_bottom_px = 10 + static_cast<LONG>(viewport.visible_row_count + 1) * (viewport.line_height_px + 1);
    Client::write_chat_bottom(native_chat, window_bottom_px);
    diagnostics_.chat_draw.write(Logger::Level::info, "Chat", "Captured Unicode chat rendered in native pass, 100 visual-row history.");
    return Client::DrawResult::suppress_native_draw;
}

Client::DrawResult Feature::try_render_unicode_chat(void* native_chat) {
    if (rendering_.device_is_lost.load(std::memory_order_acquire) || !rendering_.claim_thread()) 
    {
        return Client::DrawResult::use_native_draw;
    }

    Client::ChatSnapshot native_snapshot{};
    
    if (!Client::read_chat_history(native_chat, native_snapshot)) 
    {
        return Client::DrawResult::use_native_draw;
    }
    
    if (history_.native_owner != native_chat || !chat_history_matches(history_.native_snapshot, native_snapshot)) 
    {
        reset_chat_history(history_, native_chat, native_snapshot, diagnostics_.history_reset);
        return Client::DrawResult::use_native_draw;
    }
    
    if (std::none_of(history_.captured_messages.begin(), history_.captured_messages.end(), [](const CapturedChatMessage& message) {
            return message.logical_text.has_value();
        })) 
    {
        return Client::DrawResult::use_native_draw;
    }

    ChatViewport viewport;

    if (!read_chat_viewport(native_chat, viewport)) 
    {
        return Client::DrawResult::use_native_draw;
    }

    if (!rendering_.renderer.initialize()) 
    {
        return Client::DrawResult::use_native_draw;
    }

    Unicode::TextStyle style;

    if (!Client::read_chat_text_style(session_, viewport.fonts, viewport.mode, locale_, style)) 
    {
        diagnostics_.chat_viewport.write(Logger::Level::warning, "Chat", "Native font/style contract unavailable, native pass retained.");
        return Client::DrawResult::use_native_draw;
    }

    Microsoft::WRL::ComPtr<IDirect3DDevice9> device;
    if (!read_screen_sprite_device(viewport.sprite, device)) {
        return Client::DrawResult::use_native_draw;
    }
    D3DVIEWPORT9 device_viewport{};
    const HRESULT viewport_result = device->GetViewport(&device_viewport);
    if (FAILED(viewport_result)) {
        diagnostics_.chat_viewport.write_code(Logger::Level::warning, "Chat", "GetViewport, native chat retained", static_cast<U32>(viewport_result));
        return Client::DrawResult::use_native_draw;
    }
    if (!configure_chat_layout(device_viewport, style)) {
        diagnostics_.chat_viewport.write(Logger::Level::warning, "Chat", "Chat viewport is unavailable or shifted, native chat retained.");
        return Client::DrawResult::use_native_draw;
    }

    auto visual_rows = build_visual_chat_rows(viewport.timestamps_enabled != 0, style);

    if (visual_rows.size() != native_chat_row_limit) 
    {
        return Client::DrawResult::use_native_draw;
    }
    
    style.wrap = false;

    std::vector<PreparedChatRow> prepared_rows;
    if (!prepare_visible_chat_rows(viewport, visual_rows, style, device.Get(), prepared_rows))
    {
        diagnostics_.chat_preparation.write(Logger::Level::warning, "Chat", "Visible row preparation failed before submission, complete native pass retained.");
        return Client::DrawResult::use_native_draw;
    }

    return submit_visible_chat_rows(native_chat, viewport, prepared_rows);
}

bool Feature::long_message(void* owner, DWORD color, const char* text) noexcept {
    std::array<char, 256> copy{};
    std::string_view bytes;
    if (rendering_.claim_thread() && Client::copy_chat_text(text, copy, bytes) && bytes.size() > chat_text_byte_limit &&
        Unicode::decode_text(bytes, 0xffffffff, chat_capture_byte_limit).status == Unicode::TextStatus::ready) {
        Client::prepare_long_chat(owner, color, copy.data());
        return true;
    }
    return false;
}
Client::DrawResult Feature::draw(void* owner) noexcept {
    try {
        return try_render_unicode_chat(owner);
    } catch (...) {
        diagnostics_.chat_exception.write(Logger::Level::error, "Chat", "Exception in Unicode chat callback, native pass retained.");
        return Client::DrawResult::use_native_draw;
    }
}

} // namespace SAVi::UnicodeChat
