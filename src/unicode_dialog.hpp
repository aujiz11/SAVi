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

#include "client.hpp"
#include "text.hpp"

namespace SAVi::Fixtures {
struct DialogAccess;
}

namespace SAVi::UnicodeDialog {

inline constexpr Size byte_limit = 128;

struct Model {
    Client::DialogRequest request;
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> headers;

    bool editing() const noexcept;
    bool password() const noexcept;
    static bool capture(Client::DialogRequest request, Model& model) noexcept;
    bool response(int selected, std::wstring_view draft, std::string& bytes) const noexcept;
};

class Feature {
    public:
    Feature(Client::Session& session, Unicode::RenderContext& rendering, const std::wstring& locale) noexcept
        : session_(session), window_(session.window_binding), rendering_(rendering), locale_(locale) {}
    bool capture(Client::DialogRequest request) noexcept;
    void shown(void* owner) noexcept;
    void hidden(void* owner) noexcept;
    bool owns(void* owner) const noexcept;
    bool owns_edit(void* edit) const noexcept;
    bool text(const Client::DialogTextDraw& draw, int& height, int* width = nullptr) noexcept;
    bool layout(Client::DialogLayout& layout) noexcept;
    bool response(char button, Client::DialogResponse& response) noexcept;
    bool message(HWND window, UINT message, WPARAM wparam, LPARAM lparam, LRESULT& result) noexcept;
    bool render(void* edit, IDirect3DDevice9* device, float elapsed) noexcept;
    void observe_key(WPARAM message, const KBDLLHOOKSTRUCT& key) noexcept;
    void chain_error() noexcept;
    void destroyed() noexcept;

    private:
    friend struct SAVi::Fixtures::DialogAccess;
    enum class Phase {
        closed,
        opening,
        editing,
        blocked
    };
    struct State {
        Unicode::EditBuffer buffer{byte_limit};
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
        std::vector<Size> display_positions;
        float origin_x = 0, origin_y = 0, scroll_x = 0;
        RECT clip{};
        std::string error;
        ULONGLONG error_until = 0;
    };
    bool input_active() noexcept;
    bool edit_focused() const noexcept;
    void input_error(const char* message) noexcept;
    void block_input(const char* reason) noexcept;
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
    Client::WindowBinding& window_;
    Unicode::RenderContext& rendering_;
    const std::wstring& locale_;
    Client::InputBinding binding_;
    Model model_;
    State state_;
    U64 generation_ = 0;
    bool closing_ = false;
};

} // namespace SAVi::UnicodeDialog
