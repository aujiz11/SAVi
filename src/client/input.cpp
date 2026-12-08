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

#include "client/input.hpp"

#include "client/internal.hpp"
#include "client/profiles.hpp"
#include "common/scope_exit.hpp"

#include "unicode/input/feature.hpp"
#include "unicode/dialog/feature.hpp"
#include "samp/CInput.h"
#include "samp/CChat.h"
#include "samp/CNetGame.h"
#include "samp/CPlayerPool.h"
#include "samp/CLocalPlayer.h"
#include <MinHook.h>
#include <intrin.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <limits>
#include <type_traits>

namespace SAVi::Client {

using namespace Profiles;
using namespace Profiles::DlR1;
using namespace Profiles::Gta;
using namespace Profiles::Audio;
using namespace Profiles::Extension136;

struct InputChainProbe {
    HWND window;
    unsigned visits = 0;
};

static constexpr WPARAM input_probe_marker = 0x53415649;

using NativePeekMessage = BOOL(WINAPI*)(LPMSG, HWND, UINT, UINT, UINT);
using NativeDispatchMessage = LRESULT(WINAPI*)(const MSG*);

static NativePeekMessage original_peek_message = nullptr;
static NativeDispatchMessage original_dispatch_message = nullptr;
static WNDPROC original_native_window_proc = nullptr;

static thread_local InputChainProbe* active_input_probe = nullptr;
static LRESULT CALLBACK input_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept;

static bool extension_window_sites_match(HMODULE module) noexcept {
    const auto base = reinterpret_cast<UPtr>(module);
    auto entry = Extension136::window_entry_bytes;
    const UPtr state = base + Extension136::window_state_rva;
    std::memcpy(entry.data() + 8, &state, sizeof(state));

    auto forwarding = Extension136::window_forward_bytes;

    const UPtr previous = base + extension_previous_proc_rva;
    const UPtr dispatch_slot = base + Extension136::window_dispatch_import_rva;
    std::memcpy(forwarding.data() + 5, &previous, sizeof(previous));
    std::memcpy(forwarding.data() + 11, &dispatch_slot, sizeof(dispatch_slot));

    // Keep Win32 call-procedure cookies opaque; only CallWindowProc may use them
    decltype(&CallWindowProcA) actual = nullptr;
    return matches_live_bytes(module, extension_window_proc_rva, entry) && matches_live_bytes(module, Extension136::window_forward_rva, forwarding) &&
        read_native_field(module, Extension136::window_dispatch_import_rva, actual) && actual == &CallWindowProcA;
}

static LRESULT CALLBACK native_input_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    if (active_input_probe && active_input_probe->window == window && message == WM_NULL && wparam == input_probe_marker && lparam == 0) {
        if (active_input_probe->visits++ != 0) {
            return 0;
        }
    }

    return original_native_window_proc(window, message, wparam, lparam);
}

static bool probe_input_chain(HWND window, WNDPROC predecessor) noexcept {
    InputChainProbe probe{window};
    const auto previous = active_input_probe;

    const Common::ScopeExit restore_probe([previous]() noexcept {
        active_input_probe = previous;
    });

    active_input_probe = &probe;

    try {
        CallWindowProcW(predecessor, window, WM_NULL, input_probe_marker, 0);
        return probe.visits == 1;
    } catch (...) {
        return false;
    }
}

static bool audio_sites_match(HMODULE module) noexcept {
    const auto base = reinterpret_cast<UPtr>(module);
    auto entry = Audio::window_entry_bytes;
    const auto handler = base + Audio::exception_handler_rva;
    std::memcpy(entry.data() + 3, &handler, sizeof(handler));
    auto forwarding = Audio::window_forward_bytes;
    const auto previous = base + audio_previous_proc_rva;
    std::memcpy(forwarding.data() + 16, &previous, sizeof(previous));
    return matches_live_bytes(module, audio_window_proc_rva, entry) && matches_live_bytes(module, Audio::window_forward_rva, forwarding) &&
        matches_live_bytes(module, Audio::forward_call_rva, Audio::forward_call_bytes) &&
        matches_live_bytes(module, Audio::forward_return_rva, Audio::forward_return_bytes);
}

static bool input_chain_unchanged(const WindowBinding& binding) noexcept {
    WNDPROC current = nullptr;

    if (!binding.chain_module || !binding.downstream) {
        return false;
    }

    const bool extension = binding.chain_module == pinned_extension_module;

    if (!extension && binding.chain_module != pinned_audio_module) {
        return false;
    }

    const auto slot = extension ? extension_previous_proc_rva : audio_previous_proc_rva;
    return read_native_field(binding.chain_module, slot, current) && current == binding.downstream;
}

static bool verify_extension_chain(HWND window, WNDPROC predecessor, HMODULE& module, WNDPROC& downstream) noexcept {
    ModuleReference reference;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(predecessor), &reference.module) ||
        reinterpret_cast<UPtr>(predecessor) != reinterpret_cast<UPtr>(reference.module) + extension_window_proc_rva) {
        return false;
    }

    if (reference.module != pinned_extension_module && !file_hash_matches(reference.module, verified_extension_hash)) {
        return false;
    }

    if (!extension_window_sites_match(reference.module) || !read_native_field(reference.module, extension_previous_proc_rva, downstream) || !downstream ||
        downstream == predecessor || downstream == &input_window_proc || !probe_input_chain(window, predecessor)) {
        return false;
    }

    WNDPROC after = nullptr;

    if (!read_native_field(reference.module, extension_previous_proc_rva, after) || after != downstream) {
        return false;
    }

    HMODULE pinned = nullptr;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(predecessor), &pinned)) {
        return false;
    }

    pinned_extension_module = pinned;
    module = pinned;
    return true;
}

static bool verify_audio_chain(HWND window, WNDPROC predecessor, HMODULE& module, WNDPROC& downstream) noexcept {
    ModuleReference reference;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(predecessor), &reference.module) ||
        reinterpret_cast<UPtr>(predecessor) != reinterpret_cast<UPtr>(reference.module) + audio_window_proc_rva) {
        return false;
    }

    if (reference.module != pinned_audio_module && !file_hash_matches(reference.module, Audio::verified_audio_hash)) {
        return false;
    }

    if (!audio_sites_match(reference.module) || !read_native_field(reference.module, audio_previous_proc_rva, downstream) || !downstream ||
        downstream == predecessor || downstream == &input_window_proc || !probe_input_chain(window, predecessor)) {
        return false;
    }

    WNDPROC after = nullptr;

    if (!read_native_field(reference.module, audio_previous_proc_rva, after) || after != downstream) {
        return false;
    }

    if (reference.module != pinned_audio_module) {
        HMODULE pinned = nullptr;

        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(predecessor), &pinned)) {
            return false;
        }

        pinned_audio_module = pinned;
    }

    module = reference.module;
    return true;
}

static BOOL WINAPI input_peek_message(LPMSG message, HWND window, UINT first, UINT last, UINT flags) noexcept {
    const auto& input = active_session->window_binding;
    const auto game = reinterpret_cast<UPtr>(GetModuleHandleW(nullptr));

    if (input.thread_id.load(std::memory_order_acquire) == GetCurrentThreadId() && input.window && input.previous &&
        reinterpret_cast<UPtr>(_ReturnAddress()) == game + Gta::peek_return_rva) {
        return PeekMessageW(message, window, first, last, flags);
    }

    return original_peek_message(message, window, first, last, flags);
}

static LRESULT WINAPI input_dispatch_message(const MSG* message) noexcept {
    const auto& input = active_session->window_binding;
    const auto game = reinterpret_cast<UPtr>(GetModuleHandleW(nullptr));

    if (input.thread_id.load(std::memory_order_acquire) == GetCurrentThreadId() && input.window && input.previous &&
        reinterpret_cast<UPtr>(_ReturnAddress()) == game + Gta::dispatch_return_rva) {
        // Match the W retrieval above. Windows translates for other ANSI windows
        return DispatchMessageW(message);
    }

    return original_dispatch_message(message);
}

static LRESULT CALLBACK input_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    auto& session = *active_session;
    auto& binding = session.window_binding;
    const bool changed_chain = binding.chain_module && !input_chain_unchanged(binding);
    const auto previous = changed_chain ? binding.downstream : binding.previous;

    if (changed_chain && session.dialog && message != WM_NCDESTROY) {
        session.dialog->chain_error();
    }

    if (changed_chain && session.input && message != WM_NCDESTROY) {
        session.input->chain_error();
    }

    LRESULT result = 0;
    // Destruction must reach the predecessor and release the binding even if a
    // feature would otherwise consume this message. Snapshot before reentrancy.

    if (message != WM_NCDESTROY && session.dialog && session.dialog->message(window, message, wparam, lparam, result)) {
        return result;
    }

    if (message != WM_NCDESTROY && session.input && session.input->message(window, message, wparam, lparam, result)) {
        return result;
    }

    result = previous ? CallWindowProcW(previous, window, message, wparam, lparam) : DefWindowProcW(window, message, wparam, lparam);

    if (message == WM_LBUTTONDOWN && session.dialog) {
        session.dialog->message(window, message, wparam, lparam, result);
    }

    if (message == WM_NCDESTROY) {
        if (session.dialog) {
            session.dialog->destroyed();
        }

        if (session.input) {
            session.input->destroyed();
        }

        binding.window = nullptr;
        binding.previous = nullptr;
        binding.restore = nullptr;
        binding.restore_unicode = false;
        binding.chain_module = nullptr;
        binding.downstream = nullptr;
        session.input_binding.edit = nullptr;
        session.input_binding.owner = nullptr;
        binding.thread_id.store(0, std::memory_order_release);
    }

    return result;
}

bool owns_input_window(const WindowBinding& binding) noexcept {
    return binding.window && reinterpret_cast<WNDPROC>(GetWindowLongPtrW(binding.window, GWLP_WNDPROC)) == &input_window_proc &&
        (!binding.chain_module || input_chain_unchanged(binding));
}

bool InputAttachResult::ready() const noexcept {
    return state == InputAttachState::attached || state == InputAttachState::already_attached;
}

const char* InputAttachResult::reason() const noexcept {
    switch (state) {
    case InputAttachState::attached:
        return "Unicode window procedure attached.";
    case InputAttachState::already_attached:
        return "Unicode window procedure reused.";
    case InputAttachState::wrong_thread:
        return "Input window belongs to another thread or process, draft retained.";
    case InputAttachState::unexpected_procedure:
        return "Input window procedure is not verified DL-R1 in either A/W representation, draft retained.";
    case InputAttachState::unverified_chain:
        return "Input predecessor chain could not be verified against DL-R1, draft retained.";
    case InputAttachState::chain_changed:
        return "Input window procedure chain changed, draft retained.";
    case InputAttachState::win32_failure:
        return "Input window procedure could not be installed, draft retained.";
    default:
        return "Input device or window is unavailable, draft retained.";
    }
}

InputAttachResult attach_input_window(Session& session, InputBinding& input) noexcept {
    IDirect3DDevice9* device = nullptr;

    if (!read_native_field(input.owner, offsetof(SAMP::CInput, m_pDevice), device) || !device) {
        return {};
    }

    return attach_window(session, device);
}

static WNDPROC read_window_predecessor(HWND window) noexcept {
    return reinterpret_cast<WNDPROC>(IsWindowUnicode(window) ? GetWindowLongPtrW(window, GWLP_WNDPROC) : GetWindowLongPtrA(window, GWLP_WNDPROC));
}

InputAttachResult attach_window(Session& session, IDirect3DDevice9* device) noexcept {
    if (!device) {
        return {};
    }

    auto& input = session.window_binding;
    D3DDEVICE_CREATION_PARAMETERS parameters{};
    const auto result = device->GetCreationParameters(&parameters);

    if (FAILED(result)) {
        return {InputAttachState::unavailable, static_cast<DWORD>(result)};
    }

    const auto window = parameters.hFocusWindow;
    const auto native = reinterpret_cast<WNDPROC>(session.module_base + native_window_proc_rva);
    auto attachment = attach_input_window(input, window, native);

    if (attachment.state != InputAttachState::unexpected_procedure) {
        return attachment;
    }

    const auto predecessor = read_window_predecessor(window);
    HMODULE module = nullptr;
    WNDPROC downstream = nullptr;

    if (!verify_extension_chain(window, predecessor, module, downstream) && !verify_audio_chain(window, predecessor, module, downstream)) {
        return {InputAttachState::unverified_chain};
    }

    attachment = attach_input_window(input, window, predecessor);

    if (attachment.ready()) {
        input.chain_module = module;
        input.downstream = downstream;
        Logger::write(
            Logger::Level::info,
            "Input",
            module == pinned_extension_module ? "Verified client extension (1.0.0.136) predecessor; live forwarding reaches DL-R1 once." :
                                                "Verified audio.dll predecessor, live forwarding reaches the identified DL-R1 window procedure.");
    }

    return attachment;
}

InputAttachResult attach_input_window(WindowBinding& input, HWND window, WNDPROC expected) noexcept {
    DWORD process = 0;
    SetLastError(ERROR_SUCCESS);
    const auto thread = GetWindowThreadProcessId(window, &process);
    const auto window_error = GetLastError();

    if (!thread) {
        return {InputAttachState::unavailable, window_error};
    }

    if (thread != GetCurrentThreadId() || process != GetCurrentProcessId()) {
        return {InputAttachState::wrong_thread};
    }

    if (input.window == window && input.previous) {
        return {owns_input_window(input) ? InputAttachState::already_attached : InputAttachState::chain_changed};
    }

    if (input.window) {
        return {InputAttachState::chain_changed};
    }

    const bool unicode = IsWindowUnicode(window) != FALSE;
    SetLastError(ERROR_SUCCESS);
    const auto ansi = GetWindowLongPtrA(window, GWLP_WNDPROC);
    const auto ansi_error = GetLastError();
    SetLastError(ERROR_SUCCESS);
    const auto wide = GetWindowLongPtrW(window, GWLP_WNDPROC);
    const auto wide_error = GetLastError();
    char message[384]{};
    std::snprintf(
        message,
        sizeof(message),
        "Window attachment probe, hwnd=%p, pid=%lu, tid=%lu, unicode=%u, proc_a=%p, error_a=%lu, proc_w=%p, error_w=%lu, expected=%p.",
        static_cast<void*>(window),
        static_cast<unsigned long>(process),
        static_cast<unsigned long>(thread),
        static_cast<unsigned>(unicode),
        reinterpret_cast<void*>(ansi),
        static_cast<unsigned long>(ansi_error),
        reinterpret_cast<void*>(wide),
        static_cast<unsigned long>(wide_error),
        reinterpret_cast<void*>(expected));
    Logger::write(Logger::Level::info, "Input", message);

    if (!ansi || !wide) {
        return {InputAttachState::win32_failure, !ansi ? ansi_error : wide_error};
    }

    // A/W getters can return opaque call-procedure handles. Only a direct match
    // proves the expected native predecessor, never dereference or invoke a
    // cookie directly. CallWindowProcW handles the exact saved predecessor

    if (!expected || expected == &input_window_proc || (ansi != reinterpret_cast<LONG_PTR>(expected) && wide != reinterpret_cast<LONG_PTR>(expected))) {
        return {InputAttachState::unexpected_procedure};
    }

    SetLastError(ERROR_SUCCESS);
    const auto previous = SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&input_window_proc));
    const auto error = GetLastError();

    if (!previous) {
        return {InputAttachState::win32_failure, error};
    }

    input.window = window;
    input.previous = reinterpret_cast<WNDPROC>(previous);
    input.restore = reinterpret_cast<WNDPROC>(unicode ? wide : ansi);
    input.restore_unicode = unicode;
    input.thread_id.store(thread, std::memory_order_release);
    return {InputAttachState::attached};
}

bool rollback_input_window(WindowBinding& input) noexcept {
    if (!input.window) {
        return true;
    }

    if (input.thread_id.load(std::memory_order_acquire) != GetCurrentThreadId() || !owns_input_window(input) || !input.restore) {
        Logger::write(Logger::Level::warning, "Input", "Window rollback rejected, binding retained because SAVi does not own the current procedure.");
        return false;
    }

    SetLastError(ERROR_SUCCESS);
    const auto restored = input.restore_unicode ? SetWindowLongPtrW(input.window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(input.restore)) :
                                                  SetWindowLongPtrA(input.window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(input.restore));
    const auto error = GetLastError();

    if (!restored) {
        Logger::write_code(Logger::Level::error, "Input", "Window rollback failed, binding retained.", error);
        return false;
    }

    input.window = nullptr;
    input.previous = nullptr;
    input.restore = nullptr;
    input.restore_unicode = false;
    input.chain_module = nullptr;
    input.downstream = nullptr;
    return true;
}

namespace {
LRESULT CALLBACK keyboard_proc(int code, WPARAM message, LPARAM data) noexcept {
    if (code == HC_ACTION && active_session) {
        if (active_session->dialog) {
            active_session->dialog->observe_key(message, *reinterpret_cast<const KBDLLHOOKSTRUCT*>(data));
        }

        if (active_session->input) {
            active_session->input->observe_key(message, *reinterpret_cast<const KBDLLHOOKSTRUCT*>(data));
        }
    }

    return CallNextHookEx(nullptr, code, message, data);
}
} // namespace

HHOOK start_keyboard_observer(Session& session, TextInputOwner owner) noexcept {
    auto& binding = session.window_binding;

    if (!binding.keyboard_hook) {
        HMODULE module = nullptr;

        if (!GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&keyboard_proc), &module)) {
            return nullptr;
        }

        binding.keyboard_hook = SetWindowsHookExW(WH_KEYBOARD_LL, &keyboard_proc, module, 0);

        if (!binding.keyboard_hook) {
            return nullptr;
        }
    }

    binding.keyboard_users |= 1u << static_cast<unsigned>(owner);
    return binding.keyboard_hook;
}

void stop_keyboard_observer(Session& session, TextInputOwner owner) noexcept {
    auto& binding = session.window_binding;
    binding.keyboard_users &= ~(1u << static_cast<unsigned>(owner));

    if (!binding.keyboard_users && binding.keyboard_hook) {
        UnhookWindowsHookEx(binding.keyboard_hook);
        binding.keyboard_hook = nullptr;
    }
}

static_assert(offsetof(SAMP::CInput, m_pEditbox) == 8 && offsetof(SAMP::CInput, m_bEnabled) == 0x14e0);
static_assert(sizeof(SAMP::CInput::m_szInput) == 129 && sizeof(SAMP::CInput::m_szRecallBufffer) == 1290);

using NativeInputAction = void(__thiscall*)(SAMP::CInput*);
using NativeEditMessage = bool(__thiscall*)(void*, UINT, WPARAM, LPARAM);
using NativeEditRender = void(__thiscall*)(void*, IDirect3DDevice9*, float);
using NativeSetWide = bool(__thiscall*)(void*, const wchar_t*);
using NativeRefresh = BOOL(__cdecl*)();

static NativeInputAction original_input_open = nullptr;
static NativeInputAction original_input_close = nullptr;
static NativeInputAction original_input_process = nullptr;
static NativeInputAction original_recall_up = nullptr;
static NativeInputAction original_recall_down = nullptr;
static NativeEditMessage original_edit_message = nullptr;
static NativeEditRender original_edit_render = nullptr;
static NativeRefresh original_input_refresh = nullptr;

bool input_enabled(void* owner) noexcept {
    BOOL enabled = FALSE;
    return owner && read_native_field(owner, offsetof(SAMP::CInput, m_bEnabled), enabled) && enabled;
}

bool read_input_edit(void* owner, void*& edit) noexcept {
    return read_native_field(owner, offsetof(SAMP::CInput, m_pEditbox), edit);
}

bool project_input(const Session& session, InputBinding& binding, const std::wstring& text, Size caret, Size anchor) noexcept {
    const auto set_wide = reinterpret_cast<NativeSetWide>(session.module_base + edit_set_wide_rva);
    const int caret_index = static_cast<int>(caret), anchor_index = static_cast<int>(anchor), first_visible = 0;
    return set_wide(static_cast<U8*>(binding.edit) + edit_buffer_offset, text.c_str()) && write_native_field(binding.edit, edit_caret_offset, caret_index) &&
        write_native_field(binding.edit, edit_anchor_offset, anchor_index) && write_native_field(binding.edit, Dxut::edit_first_visible, first_visible);
}

void close_input(void* owner) {
    static_cast<SAMP::CInput*>(owner)->Close();
}

void scroll_chat_to_bottom() {
    if (auto* chat = SAMP::RefChat()) {
        chat->ScrollToBottom();
    }
}

const char* prepare_submission(const Session& session, void* native_owner, const std::string& bytes, InputSubmission& submission) {
    auto* owner = static_cast<SAMP::CInput*>(native_owner);
    SAMP::CMDPROC handler = nullptr;
    std::string parameters;
    const bool command = bytes.front() == '/';

    if (command) {
        const auto space = bytes.find(' ');
        const auto name = bytes.substr(1, space == std::string::npos ? space : space - 1);
        handler = owner->GetCommandHandler(name.c_str());

        if (handler) {
            if (bytes.size() > 128) {
                return "Native client commands accept at most 128 UTF-8 bytes, draft retained.";
            }

            if (space != std::string::npos) {
                parameters = bytes.substr(space + 1);
            }
        }
    }

    if (!handler) {
        auto* netgame = SAMP::RefNetGame();
        int state = 0;

        if (!read_native_field(netgame, offsetof(SAMP::CNetGame, m_nGameState), state) || state != SAMP::CNetGame::GAME_MODE_CONNECTED) {
            return "Client is not connected, draft retained.";
        }

        if (!command &&
            (!read_native_field(owner, offsetof(SAMP::CInput, m_pDefaultCommand), handler) ||
                reinterpret_cast<UPtr>(handler) != session.module_base + default_command_rva)) {
            return "Default chat sender differs from verified DL-R1, draft retained.";
        }
    }

    submission.route = command ? (handler ? InputRoute::local_command : InputRoute::server_command) : InputRoute::chat;
    submission.handler = handler;
    submission.parameters = std::move(parameters);
    return nullptr;
}

void dispatch_submission(void* native_owner, const std::string& bytes, const InputSubmission& submission) {
    if (submission.route == InputRoute::server_command) {
        static_cast<SAMP::CInput*>(native_owner)->Send(bytes.c_str());
    } else {
        submission.handler(submission.route == InputRoute::local_command ? submission.parameters.c_str() : bytes.c_str());
    }
}

bool read_input_render_context(const Session& session, void* edit, InputRenderContext& context) {
    void* dialog = nullptr;
    void* manager = nullptr;
    void* font_indices = nullptr;
    void* fonts = nullptr;
    void* node = nullptr;
    void* font = nullptr;
    unsigned index = 0;
    const auto& metrics = context.font.metrics;

    if (!read_native_field(edit, Dxut::edit_dialog, dialog) || !read_native_field(edit, Dxut::edit_text_rect, context.text_rect) ||
        !read_native_field(edit, Dxut::edit_colors, context.colors) || !read_native_field(dialog, Dxut::dialog_manager, manager) ||
        !read_native_field(manager, Dxut::manager_sprite, context.sprite) || !context.sprite ||
        !read_native_field(dialog, Dxut::dialog_font_indices, font_indices) || !read_native_field(font_indices, 0, index) || index > 16 ||
        !read_native_field(manager, Dxut::manager_fonts, fonts) || !read_native_field(fonts, index * sizeof(void*), node) ||
        !read_native_field(node, Dxut::font_node_font, font) || !read_font_info(session, font, context.font)) {
        return false;
    }

    int x = 0, y = 0, caption_height = 0;
    bool caption = false;

    if (!read_native_field(dialog, Dxut::dialog_x, x) || !read_native_field(dialog, Dxut::dialog_y, y) ||
        !read_native_field(dialog, Dxut::dialog_has_caption, caption) || !read_native_field(dialog, Dxut::dialog_caption_height, caption_height)) {
        return false;
    }

    OffsetRect(&context.text_rect, x, y + (caption ? caption_height : 0));

    if (context.text_rect.right <= context.text_rect.left || context.text_rect.bottom <= context.text_rect.top || metrics.tmHeight <= 0 ||
        metrics.tmHeight > 128) {
        return false;
    }

    return true;
}

static void __fastcall input_open_hook(SAMP::CInput* owner, void*) noexcept {
    original_input_open(owner);
    auto& session = *active_session;

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.features.input && session.input) {
        session.input->open(owner);
    }
}

static void __fastcall input_close_hook(SAMP::CInput* owner, void*) noexcept {
    auto& session = *active_session;

    if (session.input) {
        session.input->close(owner);
    }

    original_input_close(owner);
}

static void __fastcall input_process_hook(SAMP::CInput* owner, void*) noexcept {
    auto& session = *active_session;

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.features.input && session.input) {
        session.input->process(owner);
    } else {
        original_input_process(owner);
    }
}

static void __fastcall input_recall_up_hook(SAMP::CInput* owner, void*) noexcept {
    auto& session = *active_session;

    if (!session.input || !session.input->recall(owner, true)) {
        original_recall_up(owner);
    }
}

static void __fastcall input_recall_down_hook(SAMP::CInput* owner, void*) noexcept {
    auto& session = *active_session;

    if (!session.input || !session.input->recall(owner, false)) {
        original_recall_down(owner);
    }
}

static BOOL __cdecl input_refresh_hook() noexcept {
    auto& session = *active_session;
    auto& input = session.window_binding;
    const auto thread = input.thread_id.load(std::memory_order_acquire);

    if (thread && thread != GetCurrentThreadId()) {
        static Logger::OnceNotice wrong_thread;
        wrong_thread.write(Logger::Level::warning, "Input", "Window procedure refresh outside the input thread rejected.");
        return FALSE;
    }

    if (input.window && input.previous) {
        if (!owns_input_window(input)) {
            if (session.input) {
                session.input->chain_error();
            }

            return FALSE;
        }

        return TRUE;
    }

    return original_input_refresh();
}

static bool __fastcall edit_message_hook(void* edit, void*, UINT message, WPARAM wparam, LPARAM lparam) noexcept {
    auto& session = *active_session;
    LRESULT result = 0;

    if (session.dialog && session.dialog->owns_edit(edit) && session.dialog->message(session.window_binding.window, message, wparam, lparam, result)) {
        return true;
    }

    if (edit == session.input_binding.edit && session.input && session.input->message(session.window_binding.window, message, wparam, lparam, result)) {
        return true;
    }

    return original_edit_message(edit, message, wparam, lparam);
}

static void __fastcall edit_render_hook(void* edit, void*, IDirect3DDevice9* device, float elapsed) noexcept {
    auto& session = *active_session;

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.input && session.input->render(edit, device, elapsed)) {
        return;
    }

    original_edit_render(edit, device, elapsed);
}

InputFrame::~InputFrame() noexcept {
    if (target_) {
        write_native_field(target_, Dxut::edit_colors, colors_);
    }
}

InputFrameResult InputFrame::draw(IDirect3DDevice9* device, float elapsed) {
    const std::array<DWORD, 4> transparent{};

    if (!write_native_field(edit_, Dxut::edit_colors, transparent)) {
        return InputFrameResult::unavailable;
    }

    target_ = edit_;
    original_edit_render(edit_, device, elapsed);
    const bool restored = write_native_field(edit_, Dxut::edit_colors, colors_);

    if (restored) {
        target_ = nullptr;
    }

    const auto flushed = flush_sprite(sprite_);
    return restored && SUCCEEDED(flushed) ? InputFrameResult::ready : InputFrameResult::failed;
}

bool input_sprite_matches(void* sprite, IDirect3DDevice9* device) {
    Microsoft::WRL::ComPtr<IDirect3DDevice9> actual;
    return SUCCEEDED(vtable_method<SpriteGetDevice>(sprite, 3)(sprite, actual.GetAddressOf())) && actual.Get() == device;
}

void register_window_hooks(Session& candidate, HookSet& hooks) {
    if (!candidate.features.input && !candidate.features.dialog) {
        return;
    }

    const Size start = hooks.count;
    const std::array bindings = {
        HookBinding{native_window_proc_rva, reinterpret_cast<void*>(&native_input_window_proc), reinterpret_cast<void**>(&original_native_window_proc)},
        HookBinding{input_refresh_rva, reinterpret_cast<void*>(&input_refresh_hook), reinterpret_cast<void**>(&original_input_refresh)},
        HookBinding{edit_render_rva, reinterpret_cast<void*>(&edit_render_hook), reinterpret_cast<void**>(&original_edit_render)},
        HookBinding{0, reinterpret_cast<void*>(&input_peek_message), reinterpret_cast<void**>(&original_peek_message), reinterpret_cast<void*>(&PeekMessageA)},
        HookBinding{
            0,
            reinterpret_cast<void*>(&input_dispatch_message),
            reinterpret_cast<void**>(&original_dispatch_message),
            reinterpret_cast<void*>(&DispatchMessageA)},
    };

    for (const auto& binding : bindings) {
        if (!hooks.create(candidate, binding)) {
            hooks.rollback(candidate, start);
            candidate.features.input = candidate.features.dialog = false;
            return;
        }
    }
}

void register_input_hooks(Session& candidate, HookSet& hooks) {
    if (!candidate.features.input) {
        return;
    }

    const Size start = hooks.count;
    const std::array bindings = {
        HookBinding{input_open_rva, reinterpret_cast<void*>(&input_open_hook), reinterpret_cast<void**>(&original_input_open)},
        HookBinding{input_close_rva, reinterpret_cast<void*>(&input_close_hook), reinterpret_cast<void**>(&original_input_close)},
        HookBinding{input_process_rva, reinterpret_cast<void*>(&input_process_hook), reinterpret_cast<void**>(&original_input_process)},
        HookBinding{input_recall_up_rva, reinterpret_cast<void*>(&input_recall_up_hook), reinterpret_cast<void**>(&original_recall_up)},
        HookBinding{input_recall_down_rva, reinterpret_cast<void*>(&input_recall_down_hook), reinterpret_cast<void**>(&original_recall_down)},
        HookBinding{edit_message_rva, reinterpret_cast<void*>(&edit_message_hook), reinterpret_cast<void**>(&original_edit_message)},
    };

    for (const auto& binding : bindings) {
        if (!hooks.create(candidate, binding)) {
            hooks.rollback(candidate, start);
            candidate.features.input = false;
            return;
        }
    }
}

} // namespace SAVi::Client

#if defined(SAVI_BUILD_TESTS)
namespace SAVi::Fixtures {
bool verify_input_chain_for_fixture(HWND window, WNDPROC predecessor, WNDPROC native) noexcept {
    const auto saved = Client::original_native_window_proc;
    auto* target = reinterpret_cast<void*>(native);

    if (MH_CreateHook(target, reinterpret_cast<void*>(&Client::native_input_window_proc), reinterpret_cast<void**>(&Client::original_native_window_proc)) !=
        MH_OK) {
        return false;
    }

    const bool enabled = MH_EnableHook(target) == MH_OK;
    const bool verified = enabled && Client::probe_input_chain(window, predecessor);
    MH_RemoveHook(target);
    Client::original_native_window_proc = saved;
    return verified;
}
} // namespace SAVi::Fixtures
#endif

#if defined(SAVI_BUILD_TESTS)
#include "client_test_access.hpp"

namespace SAVi::Fixtures {
bool extension_window_sites_match(HMODULE module) noexcept {
    return Client::extension_window_sites_match(module);
}
bool input_chain_unchanged(const Client::WindowBinding& binding) noexcept {
    return Client::input_chain_unchanged(binding);
}
WNDPROC read_window_predecessor(HWND window) noexcept {
    return Client::read_window_predecessor(window);
}

} // namespace SAVi::Fixtures
#endif
