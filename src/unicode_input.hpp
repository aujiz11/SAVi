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
#include "text.hpp"
#include <array>

namespace SAVi::Fixtures {
struct InputAccess;
}

namespace SAVi::UnicodeInput {

using Unicode::TextStatus;
inline constexpr Size byte_limit = 255;

class InputBuffer {
    public:
    explicit InputBuffer(Size limit) noexcept : edit_(limit) {}
    const std::wstring& text() const noexcept {
        return edit_.text();
    }
    Size caret() const noexcept {
        return edit_.caret();
    }
    Size anchor() const noexcept {
        return edit_.anchor();
    }
    void select(Size caret, Size anchor) noexcept {
        edit_.select(caret, anchor);
    }
    TextStatus replace(std::wstring_view text) noexcept {
        return edit_.replace(text);
    }
    TextStatus assign(std::wstring_view text) noexcept {
        return edit_.assign(text);
    }
    void erase(bool backward) noexcept {
        edit_.erase(backward);
    }
    void move(bool backward, bool extend, bool word = false) noexcept {
        edit_.move(backward, extend, word);
    }
    TextStatus begin_edit() noexcept {
        return edit_.begin_edit();
    }
    void finish_edit() noexcept {
        edit_.finish_edit();
    }
    void cancel_edit() noexcept {
        edit_.cancel_edit();
    }
    void remember();
    void recall(bool backward);

    private:
    Unicode::EditBuffer edit_;
    std::array<std::wstring, 10> history_;
    Size history_size_ = 0;
    Size recall_index_ = 0;
    std::wstring saved_draft_;
};

bool copy_clipboard_text(const wchar_t* value, SIZE_T capacity_bytes, std::wstring& text);

class Feature {
    public:
    Feature(Client::Session& session, Client::InputBinding& binding, Unicode::RenderContext& rendering, const std::wstring& locale) noexcept
        : session_(session), binding_(binding), window_(session.window_binding), rendering_(rendering), locale_(locale) {}
    Feature(const Feature&) = delete;
    Feature& operator=(const Feature&) = delete;
    void open(void* owner) noexcept;
    void close(void* owner) noexcept;
    void process(void* owner) noexcept;
    bool recall(void* owner, bool backward) noexcept;
    bool message(HWND window, UINT message, WPARAM wparam, LPARAM lparam, LRESULT& result) noexcept;
    bool render(void* edit, IDirect3DDevice9* device, float elapsed) noexcept;
    void destroyed() noexcept;
    void chain_error() noexcept;
    void observe_key(WPARAM message, const KBDLLHOOKSTRUCT& key) noexcept;

    private:
    friend struct SAVi::Fixtures::InputAccess;

    enum class Phase {
        closed,
        opening,
        editing,
        blocked
    };

    struct State {
        InputBuffer buffer{byte_limit};
        Phase phase = Phase::closed;
        bool rendering_available = false;
        bool composing = false;
        bool block_enter = false;
        bool dragging = false;
        HHOOK keyboard_hook = nullptr;
        unsigned modifiers = 0;
        bool injected_backspace = false;
        bool hardware_backspace = false;
        bool replacement_pending = false;
        wchar_t high_surrogate = 0;
        std::wstring composition;
        Size composition_caret = 0;
        std::shared_ptr<const Unicode::PreparedText> layout;
        float origin_x = 0;
        float origin_y = 0;
        float scroll_x = 0;
        RECT clip{};
        std::string error;
        ULONGLONG error_until = 0;
    };

    bool input_active() noexcept;
    void input_error(const char* message) noexcept;
    void block_input(const char* reason) noexcept;
    bool prepare_input() noexcept;
    bool project_input() noexcept;
    bool replace_input(std::wstring_view text) noexcept;
    void input_character(U32 scalar) noexcept;
    void input_ime_composition(HWND window, LPARAM flags);
    void submit_input(void* owner);
    bool handle_input_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam, LRESULT& result);
    void input_click(LPARAM position, bool extend) noexcept;
    bool copy_input_selection(HWND window) noexcept;
    Unicode::StyledText input_display_text(Size& caret);
    bool draw_input(void* edit, IDirect3DDevice9* device, float elapsed);

    Client::Session& session_;
    Client::InputBinding& binding_;
    Client::WindowBinding& window_;
    Unicode::RenderContext& rendering_;
    const std::wstring& locale_;
    State state_;
};

} // namespace SAVi::UnicodeInput
