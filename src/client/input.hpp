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
#include "client/drawing.hpp"
#include <d3d9.h>
#include <array>
#include <atomic>
#include <string>

namespace SAVi::Client {

struct Session;

struct WindowBinding {
    HWND window = nullptr;
    WNDPROC previous = nullptr;
    WNDPROC restore = nullptr;
    bool restore_unicode = false;
    HMODULE chain_module = nullptr;
    WNDPROC downstream = nullptr;
    std::atomic<DWORD> thread_id{0};
    HHOOK keyboard_hook = nullptr;
    unsigned keyboard_users = 0;
};

struct InputBinding {
    void* owner = nullptr;
    void* edit = nullptr;
};

enum class InputAttachState {
    attached,
    already_attached,
    unavailable,
    wrong_thread,
    unexpected_procedure,
    unverified_chain,
    chain_changed,
    win32_failure
};

struct InputAttachResult {
    InputAttachState state = InputAttachState::unavailable;
    DWORD error = ERROR_SUCCESS;

    bool ready() const noexcept;
    const char* reason() const noexcept;
};

struct InputRenderContext {
    RECT text_rect{};
    void* sprite = nullptr;
    FontInfo font;
    std::array<DWORD, 4> colors{};
};

enum class TextInputOwner {
    chat,
    dialog
};

enum class InputRoute {
    local_command,
    server_command,
    chat
};

struct InputSubmission {
    InputRoute route = InputRoute::chat;
    void(__cdecl* handler)(const char*) = nullptr;
    std::string parameters;
};

enum class InputFrameResult {
    unavailable,
    failed,
    ready
};

class InputFrame {
    public:
    InputFrame(void* edit, const InputRenderContext& context) noexcept : edit_(edit), sprite_(context.sprite), colors_(context.colors) {}
    ~InputFrame() noexcept;
    InputFrame(const InputFrame&) = delete;
    InputFrame& operator=(const InputFrame&) = delete;

    InputFrameResult draw(IDirect3DDevice9* device, float elapsed);

    private:
    void* edit_;
    void* sprite_;
    std::array<DWORD, 4> colors_;
    void* target_ = nullptr;
};

bool owns_input_window(const WindowBinding& binding) noexcept;
InputAttachResult attach_input_window(Session& session, InputBinding& binding) noexcept;
InputAttachResult attach_window(Session& session, IDirect3DDevice9* device) noexcept;
InputAttachResult attach_input_window(WindowBinding& binding, HWND window, WNDPROC expected) noexcept;
bool rollback_input_window(WindowBinding& binding) noexcept;

HHOOK start_keyboard_observer(Session& session, TextInputOwner owner) noexcept;
void stop_keyboard_observer(Session& session, TextInputOwner owner) noexcept;

bool input_enabled(void* owner) noexcept;
bool read_input_edit(void* owner, void*& edit) noexcept;

bool project_input(const Session& session, InputBinding& binding, const std::wstring& text, Size caret, Size anchor) noexcept;
void close_input(void* owner);
void scroll_chat_to_bottom();

const char* prepare_submission(const Session& session, void* owner, const std::string& bytes, InputSubmission& submission);
void dispatch_submission(void* owner, const std::string& bytes, const InputSubmission& submission);
bool read_input_render_context(const Session& session, void* edit, InputRenderContext& context);

bool input_sprite_matches(void* sprite, IDirect3DDevice9* device);

} // namespace SAVi::Client
