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

#include "unicode_input.hpp"
#include "common/types.hpp"
#include "common/scope_exit.hpp"
#include <imm.h>
#include <windowsx.h>
#include <algorithm>
#include <cwchar>
#include <cwctype>

namespace SAVi::UnicodeInput {
using Unicode::encode_text;
void InputBuffer::remember() {
    edit_.finish_edit();
    if (!edit_.text().empty()) {
        auto history = history_;
        for (Size i = std::min(history_size_, history_.size() - 1); i; --i) {
            history[i] = history_[i - 1];
        }
        history[0] = edit_.text();
        history_.swap(history);
        history_size_ = std::min(history_size_ + 1, history_.size());
    }
    recall_index_ = 0;
    saved_draft_.clear();
}

void InputBuffer::recall(bool backward) {
    edit_.finish_edit();
    if (backward) {
        if (recall_index_ >= history_size_) {
            return;
        }
        if (!recall_index_) {
            saved_draft_ = edit_.text();
        }
        if (edit_.assign(history_[recall_index_]) == TextStatus::ready) {
            ++recall_index_;
        }
    } else if (recall_index_) {
        const auto index = recall_index_ - 1;
        if (edit_.assign(index ? history_[index - 1] : saved_draft_) == TextStatus::ready) {
            recall_index_ = index;
        }
    }
}

// Clipboard, IME and scoped keyboard observation
bool copy_clipboard_text(const wchar_t* value, SIZE_T capacity_bytes, std::wstring& text) {
    return Client::copy_clipboard_text(value, capacity_bytes, byte_limit, text);
}

bool Feature::copy_input_selection(HWND window) noexcept {
    const auto& buffer = state_.buffer;
    const auto start = std::min(buffer.caret(), buffer.anchor());
    const auto length = std::max(buffer.caret(), buffer.anchor()) - start;
    return Client::write_clipboard_text(window, std::wstring_view(buffer.text()).substr(start, length));
}

void Feature::observe_key(WPARAM message, const KBDLLHOOKSTRUCT& key) noexcept {
    if (input_active() && state_.phase == Phase::editing && GetForegroundWindow() == window_.window) {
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

// Editing and submission
void Feature::input_error(const char* message) noexcept {
    auto& input = state_;
    try {
        const auto now = GetTickCount64();
        if (input.error != message || now >= input.error_until) {
            Logger::write(Logger::Level::warning, "Input", message);
            MessageBeep(MB_ICONWARNING);
        }
        input.error = message;
        input.error_until = now + 4000;
    } catch (...) {
        Logger::write(Logger::Level::error, "Input", "Unable to publish input error, draft retained.");
    }
}

bool Feature::input_active() noexcept {
    const auto& input = state_;
    return window_.thread_id.load(std::memory_order_acquire) == GetCurrentThreadId() && input.phase != Phase::closed && binding_.owner &&
        Client::input_enabled(binding_.owner);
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
        Client::stop_keyboard_observer(session_, Client::TextInputOwner::chat);
        input.keyboard_hook = nullptr;
    }
    input_error(reason);
}

bool Feature::project_input() noexcept {
    auto& input = state_;
    void* current = nullptr;
    if (input.phase == Phase::blocked || input.phase == Phase::closed) {
        return false;
    }
    if (window_.thread_id.load(std::memory_order_acquire) != GetCurrentThreadId() || !binding_.owner || !window_.window || !window_.previous) {
        block_input("Input window binding unavailable, draft retained and sending blocked.");
        return false;
    }
    if (!Client::owns_input_window(window_)) {
        chain_error();
        return false;
    }
    if (!input.keyboard_hook) {
        block_input("Input keyboard observer unavailable, draft retained and sending blocked.");
        return false;
    }
    if (!Client::read_input_edit(binding_.owner, current) || !current) {
        block_input("Input edit control unavailable, draft retained and sending blocked.");
        return false;
    }
    binding_.edit = current;
    const bool written = Client::project_input(session_, binding_, input.buffer.text(), input.buffer.caret(), input.buffer.anchor());
    if (!written) {
        block_input("Input projection failed, draft retained and sending blocked.");
    }
    input.layout.reset();
    return written;
}

bool Feature::replace_input(std::wstring_view text) noexcept {
    auto& input = state_;
    const auto result = input.buffer.replace(text);
    if (result != Unicode::TextStatus::ready) {
        project_input();
        input_error(
            result == Unicode::TextStatus::too_long ? "Input limit is 255 UTF-8 bytes, edit rejected." :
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

void Feature::submit_input(void* owner) {
    auto& input = state_;
    if (!input_active() || owner != binding_.owner) {
        input_error("Input session is closed or unavailable, draft retained.");
        return;
    }
    if (input.phase != Phase::editing) {
        if (!input.error.empty()) {
            input_error(input.error.c_str());
        } else {
            input_error("Unicode input preparation is incomplete, draft retained.");
        }
        return;
    }
    if (input.composing || input.block_enter || input.high_surrogate) {
        input_error("Input composition or Unicode scalar is incomplete, draft retained.");
        return;
    }
    if (!window_.window || !window_.previous) {
        block_input("Input window binding unavailable, draft retained and sending blocked.");
        return;
    }
    if (!Client::owns_input_window(window_)) {
        chain_error();
        return;
    }
    if (!input.keyboard_hook) {
        block_input("Input keyboard observer unavailable, draft retained and sending blocked.");
        return;
    }
    if (input.buffer.text().empty()) {
        Client::close_input(owner);
        return;
    }
    if (!input.rendering_available || rendering_.device_is_lost.load(std::memory_order_acquire)) {
        input_error("Input renderer is unavailable, draft retained and sending blocked.");
        return;
    }
    auto encoded = Unicode::encode_text(input.buffer.text(), byte_limit);
    if (encoded.status != Unicode::TextStatus::ready) {
        input_error("UTF-8 submission unavailable, draft retained.");
        return;
    }
    Client::InputSubmission submission;
    if (const auto error = Client::prepare_submission(session_, owner, encoded.bytes, submission)) {
        input_error(error);
        return;
    }
    input.buffer.remember();
    Client::dispatch_submission(owner, encoded.bytes, submission);
    Logger::write(
        Logger::Level::info,
        "Input",
        submission.route == Client::InputRoute::server_command    ? "UTF-8 server command dispatched through native sender." :
            submission.route == Client::InputRoute::local_command ? "Native client command handled locally." :
                                                                    "UTF-8 chat dispatched through native sender.");
    input.buffer.assign({});
    project_input();
    Client::scroll_chat_to_bottom();
    Client::close_input(owner);
}

bool Feature::handle_input_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam, LRESULT& result) {
    auto& input = state_;
    if (!input_active()) {
        return false;
    }
    if (input.phase == Phase::editing && !Client::owns_input_window(window_)) {
        chain_error();
    }
    if (input.phase != Phase::editing) {
        result = 0;
        if ((message == WM_KEYUP || message == WM_CHAR) && wparam == VK_ESCAPE) {
            Client::close_input(binding_.owner);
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
            Client::close_input(binding_.owner);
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
            input_error("Unicode clipboard unavailable or exceeds the 255-byte input limit, paste rejected.");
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
            return true; // Recall follows the native key-release policy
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
        if (wparam == VK_UP || wparam == VK_DOWN) {
            if (!input.composing) {
                input.high_surrogate = 0;
                input.buffer.recall(wparam == VK_UP);
                project_input();
            }
            return true; // Do not invoke ClientHandleKeyRelease's recall again.
        }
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

bool Feature::prepare_input() noexcept {
    if (!Client::read_input_edit(binding_.owner, binding_.edit) || !binding_.edit) {
        block_input("Input edit control unavailable, draft retained and sending blocked.");
        return false;
    }
    const auto attachment = Client::attach_input_window(session_, binding_);
    if (!attachment.ready()) {
        if (attachment.error) {
            Logger::write_code(Logger::Level::warning, "Input", attachment.reason(), attachment.error);
        }
        block_input(attachment.reason());
        return false;
    }
    if (state_.keyboard_hook) {
        Client::stop_keyboard_observer(session_, Client::TextInputOwner::chat);
        state_.keyboard_hook = nullptr;
    }
    SetLastError(ERROR_SUCCESS);
    state_.keyboard_hook = Client::start_keyboard_observer(session_, Client::TextInputOwner::chat);
    if (!state_.keyboard_hook) {
        Logger::write_code(Logger::Level::warning, "Input", "Keyboard observer registration failed.", GetLastError());
        block_input("Input keyboard observer unavailable, draft retained and sending blocked.");
    } else if (project_input()) {
        state_.phase = Phase::editing;
        state_.error.clear();
        state_.error_until = 0;
        if (attachment.state == Client::InputAttachState::attached) {
            Logger::write(Logger::Level::info, "Input", "Unicode window procedure installed above the verified input chain.");
        }
        return true;
    }
    if (attachment.state == Client::InputAttachState::attached) {
        if (!Client::rollback_input_window(window_)) {
            Logger::write(Logger::Level::error, "Input", "Input preparation failed, live window binding retained for safe forwarding.");
        }
    }
    return false;
}

void Feature::open(void* owner) noexcept {
    auto& input = state_;
    if (!rendering_.claim_thread()) {
        Logger::write(Logger::Level::warning, "Input", "Input open outside the render thread rejected, draft retained.");
        return;
    }
    const auto thread = window_.thread_id.load(std::memory_order_acquire);
    if (thread && thread != GetCurrentThreadId()) {
        Logger::write(Logger::Level::warning, "Input", "Input open outside the bound window thread rejected, draft retained.");
        return;
    }
    window_.thread_id.store(GetCurrentThreadId(), std::memory_order_release);
    binding_.owner = owner;
    input.phase = Phase::opening;
    input.buffer.finish_edit();
    input.injected_backspace = false;
    input.hardware_backspace = false;
    input.replacement_pending = false;
    input.modifiers = ((GetAsyncKeyState(VK_LCONTROL) & 0x8000) ? 1u : 0u) | ((GetAsyncKeyState(VK_RCONTROL) & 0x8000) ? 2u : 0u) |
        ((GetAsyncKeyState(VK_LMENU) & 0x8000) ? 8u : 0u) | ((GetAsyncKeyState(VK_RMENU) & 0x8000) ? 16u : 0u);
    input.rendering_available = false;
    input.composing = false;
    input.block_enter = false;
    input.high_surrogate = 0;
    input.composition.clear();
    if (!prepare_input()) {
        return;
    }
    DefWindowProcW(window_.window, WM_IME_SETCONTEXT, TRUE, ISC_SHOWUIALL & ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW));
}

void Feature::close(void* owner) noexcept {
    auto& input = state_;
    if (window_.thread_id.load(std::memory_order_acquire) == GetCurrentThreadId() && owner == binding_.owner) {
        if (input.replacement_pending) {
            input.buffer.cancel_edit();
            project_input();
        } else {
            input.buffer.finish_edit();
        }

        if (input.composing && window_.window) {
            if (const auto context = ImmGetContext(window_.window)) {
                ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
                ImmReleaseContext(window_.window, context);
            }
        }

        input.composing = false;
        input.composition.clear();
        input.high_surrogate = 0;
        input.layout.reset();
        input.dragging = false;

        if (window_.window && GetCapture() == window_.window) {
            ReleaseCapture();
        }

        if (window_.window) {
            DefWindowProcW(window_.window, WM_IME_SETCONTEXT, TRUE, 0);
        }

        if (input.keyboard_hook) {
            Client::stop_keyboard_observer(session_, Client::TextInputOwner::chat);
            input.keyboard_hook = nullptr;
        }
        input.phase = Phase::closed;
        input.rendering_available = false;
    }
}

void Feature::process(void* owner) noexcept {
    if (window_.thread_id.load(std::memory_order_acquire) != GetCurrentThreadId()) {
        static Logger::OnceNotice wrong_thread;
        wrong_thread.write(Logger::Level::warning, "Input", "Submission outside the input thread rejected, Unicode draft retained.");
        return;
    }
    try {
        submit_input(owner);
    } catch (...) {
        input_error("UTF-8 submission failed, draft retained.");
    }
}

bool Feature::recall(void* owner, bool backward) noexcept {
    if (!input_active() || owner != binding_.owner) {
        return false;
    }
    if (state_.phase != Phase::editing) {
        return true;
    }
    try {
        state_.buffer.recall(backward);
        project_input();
    } catch (...) {
        input_error("Unicode history unavailable, draft retained.");
    }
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
void Feature::destroyed() noexcept {
    if (state_.keyboard_hook) {
        Client::stop_keyboard_observer(session_, Client::TextInputOwner::chat);
        state_.keyboard_hook = nullptr;
    }
    state_.buffer.cancel_edit();
    state_.phase = Phase::closed;
    state_.rendering_available = false;
    state_.composing = false;
    state_.composition.clear();
    state_.dragging = false;
    state_.replacement_pending = false;
    state_.high_surrogate = 0;
    state_.layout.reset();
}
void Feature::chain_error() noexcept {
    block_input("Input window procedure chain changed, draft retained and sending blocked.");
}

// Layout, caret and selection
void Feature::input_click(LPARAM position, bool extend) noexcept {
    auto& input = state_;
    if (!input.layout || input.composing) {
        return;
    }

    Unicode::PreparedText::Hit hit;

    if (input.layout->hit_point(
            static_cast<float>(GET_X_LPARAM(position)) - input.origin_x, static_cast<float>(GET_Y_LPARAM(position)) - input.origin_y, hit)) {
        const auto caret = hit.position + (hit.trailing ? hit.length : 0);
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
    const auto first = std::min(input.buffer.caret(), input.buffer.anchor());
    const auto last = std::max(input.buffer.caret(), input.buffer.anchor());
    std::vector<Unicode::PreparedText::Hit> selection_hits;

    if (!input.composing && last != first) {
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
        uploaded, device, input.origin_x, input.origin_y, clip, selected, (GetTickCount64() / 500) % 2 == 0 ? &caret_rect : nullptr);

    if (!input.rendering_available) {
        input_error("Unicode input drawing unavailable, draft retained.");
    } else if (input.phase == Phase::editing) {
        static Logger::OnceNotice rendered;
        rendered.write(Logger::Level::info, "Input", "Unicode input rendered with shared DirectWrite caret and hit testing.");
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

bool Feature::render(void* edit, IDirect3DDevice9* device, float elapsed) noexcept {
    void* current = nullptr;

    if (!input_active() || !Client::read_input_edit(binding_.owner, current) || edit != current) {
        return false;
    }

    try {
        if (state_.phase == Phase::editing && !Client::owns_input_window(window_)) {
            chain_error();
        }
        if (state_.phase == Phase::opening) {
            return false;
        }
        if (state_.phase == Phase::editing && edit != binding_.edit && !project_input()) {
            return false;
        }
        if (draw_input(edit, device, elapsed)) {
            return true;
        }
        state_.rendering_available = false;
    } catch (...) {
        state_.rendering_available = false;
        input_error("Unicode input drawing failed, draft retained.");
    }
    return false;
}

} // namespace SAVi::UnicodeInput
