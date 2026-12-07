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
#include "client.hpp"
#include <deque>
#include <optional>
#include <vector>

namespace SAVi::Fixtures {
struct ChatAccess;
}

namespace SAVi::UnicodeChat {
struct CapturedChatMessage {
    std::vector<Client::ChatRow> native_rows;
    std::optional<Unicode::StyledText> logical_text;
    Client::ChatRow first_row_header{};
    std::optional<Unicode::TextStyle> cached_wrap_style;
    std::vector<Unicode::StyledText> wrapped_lines;
    bool cached_timestamps_enabled = false;
};

struct ChatHistory {
    void* native_owner = nullptr;
    Client::ChatSnapshot native_snapshot{};
    std::deque<CapturedChatMessage> captured_messages;
    Size native_row_count = 0;
};

struct ChatInsertionMetadata {
    int entry_type;
    DWORD text_color;
    DWORD prefix_color;
    bool has_prefix;
    Size native_row_count;
};

void append_captured_message(ChatHistory& history, CapturedChatMessage message, const Client::ChatSnapshot& after);
bool matches_native_chat_insertion(
    const Client::ChatSnapshot& before,
    const Client::ChatSnapshot& after,
    const ChatInsertionMetadata& insertion,
    std::string_view text,
    std::string_view prefix);

// Layout uses the native sprite's unshifted viewport and retains 45 px side margins
bool configure_chat_layout(const D3DVIEWPORT9& viewport, Unicode::TextStyle& style) noexcept;

class Feature {
    public:
    Feature(Client::Session& session, Unicode::RenderContext& rendering, const std::wstring& locale) noexcept
        : session_(session), rendering_(rendering), locale_(locale) {}
    Feature(const Feature&) = delete;
    Feature& operator=(const Feature&) = delete;
    void add(const Client::ChatInsertion& insertion) noexcept;
    Client::DrawResult draw(void* owner) noexcept;
    bool long_message(void* owner, DWORD color, const char* text) noexcept;

    private:
    friend struct SAVi::Fixtures::ChatAccess;

    struct ChatCapture {
        ChatInsertionMetadata insertion;
        Client::ChatSnapshot before{};
        std::array<char, Client::chat_capture_byte_limit + 1> text_copy{};
        std::array<char, Client::chat_prefix_byte_limit + 1> prefix_copy{};
        std::string_view text_bytes;
        std::string_view prefix_bytes;
        std::optional<Unicode::StyledText> logical_text;
    };

    struct VisualChatRow {
        Client::ChatRow native_row{};
        std::optional<Unicode::StyledText> unicode_text;
    };

    struct PreparedChatRow {
        VisualChatRow* visual_row;
        std::string timestamp_text;
        int prefix_width_px = 0;
        Unicode::Renderer::UploadedText uploaded_text;
        Microsoft::WRL::ComPtr<IDirect3DTexture9> retained_texture;
    };

    bool capture_chat_input(void* native_chat, const char* input_text, const char* input_prefix, ChatCapture& capture) noexcept;
    std::deque<VisualChatRow> build_visual_chat_rows(bool timestamps, Unicode::TextStyle style);
    bool prepare_native_chat_row(const Client::ChatViewport& viewport, const Client::ChatRow& native_row, PreparedChatRow& row);
    bool prepare_visible_chat_rows(
        const Client::ChatViewport& viewport,
        std::deque<VisualChatRow>& rows,
        const Unicode::TextStyle& style,
        IDirect3DDevice9* device,
        std::vector<PreparedChatRow>& prepared);
    Client::DrawResult submit_visible_chat_rows(void* owner, const Client::ChatViewport& viewport, std::vector<PreparedChatRow>& prepared);
    Client::DrawResult try_render_unicode_chat(void* owner);

    Client::Session& session_;
    Unicode::RenderContext& rendering_;
    const std::wstring& locale_;
    ChatHistory history_;
    bool submission_failed_ = false;
    struct Diagnostics {
        Logger::OnceNotice invalid_chat, chat_draw, history_reset, chat_capture, chat_association, chat_viewport, chat_preparation, chat_exception;
        Logger::OnceNotice chat_layout;
    } diagnostics_;
};

} // namespace SAVi::UnicodeChat
