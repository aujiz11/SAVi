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
#include "unicode/chat/history.hpp"
#include "client/chat.hpp"
#include "unicode/renderer.hpp"

#include <deque>
#include <optional>
#include <vector>

namespace SAVi::Fixtures {

struct ChatAccess;
}

namespace SAVi::UnicodeChat {

// Owned chat history and insertion metadata

// Layout uses the native sprite's unshifted viewport and retains 45 px side margins
bool configure_chat_layout(const D3DVIEWPORT9& viewport, Unicode::TextStyle& style) noexcept;

enum class DrawResult {
    use_native_draw,
    suppress_native_draw
};

// Chat capture and drawing

class Feature {
    public:
    Feature(Client::Session& session, Unicode::RenderContext& rendering, const std::wstring& locale) noexcept;
    Feature(const Feature&) = delete;
    Feature& operator=(const Feature&) = delete;

    void add(const Client::ChatInsertion& insertion) noexcept;
    UnicodeChat::DrawResult draw(void* owner) noexcept;
    bool long_message(void* owner, DWORD color, const char* text) noexcept;

    private:
    friend struct SAVi::Fixtures::ChatAccess;

    struct ChatCapture {
        Client::ChatInsertionMetadata insertion;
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

    UnicodeChat::DrawResult submit_visible_chat_rows(void* owner, const Client::ChatViewport& viewport, std::vector<PreparedChatRow>& prepared);
    UnicodeChat::DrawResult try_render_unicode_chat(void* owner);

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
