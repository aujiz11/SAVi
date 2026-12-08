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

#include "client/dialog.hpp"

#include "client/internal.hpp"
#include "client/profiles.hpp"
#include "common/scope_exit.hpp"

#include "unicode/dialog/feature.hpp"
#include "samp/CDialog.h"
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

namespace {
struct DialogDispatch {
    void* owner = nullptr;
    bool showing = false;
    bool drawing = false;
    const UnicodeDialog::DialogResponse* response = nullptr;
    std::array<char, Dialog::list_item_size> item{};
};

using NativeDialogShow = void(__thiscall*)(void*, int, int, const char*, const char*, const char*, const char*, BOOL);
using NativeDialogAction = void(__thiscall*)(void*);
using NativeDialogClose = void(__thiscall*)(void*, char);
using NativeDialogWidth = int(__thiscall*)(void*, const char*);
using NativeFontDraw = int(WINAPI*)(void*, void*, const char*, int, RECT*, DWORD, DWORD);
using NativeEditText = const char*(__thiscall*)(void*);
using NativeListItem = void*(__thiscall*)(void*, int);
using NativeDialogEditRender = void(__thiscall*)(void*, IDirect3DDevice9*, float);

NativeDialogShow original_dialog_show = nullptr;
NativeDialogAction original_dialog_hide = nullptr, original_dialog_draw = nullptr, original_dialog_recalc = nullptr;
NativeDialogClose original_dialog_close = nullptr;
NativeDialogWidth original_dialog_width = nullptr;
NativeFontDraw original_font_draw = nullptr;
NativeEditText original_edit_text = nullptr;
NativeListItem original_list_item = nullptr;
NativeDialogEditRender original_dialog_edit_render = nullptr;
thread_local DialogDispatch* dialog_dispatch = nullptr;
class DialogScope {
    public:
    explicit DialogScope(DialogDispatch& dispatch) noexcept : previous_(dialog_dispatch) {
        dialog_dispatch = &dispatch;
    }

    ~DialogScope() {
        dialog_dispatch = previous_;
    }

    private:
    DialogDispatch* previous_;
};

bool dialog_is_scoped() noexcept {
    return active_session && active_session->hooks_are_active.load(std::memory_order_acquire) && active_session->features.dialog && active_session->dialog &&
        dialog_dispatch && active_session->dialog->owns(dialog_dispatch->owner);
}
} // namespace

static NativeLabelDraw original_extension_dialog_body = nullptr;

bool copy_dialog_text(const char* source, Size limit, std::string& text) {
    if (!source || limit > 4095) {
        return false;
    }

    std::array<char, 4096> bytes{};
    Size copied = 0;

    while (copied <= limit) {
        const auto address = reinterpret_cast<UPtr>(source) + copied;
        const Size count = std::min(limit + 1 - copied, 4096u - (address & 4095u));
        SIZE_T read = 0;

        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), bytes.data() + copied, count, &read) || read != count) {
            return false;
        }

        if (const auto* terminator = static_cast<const char*>(std::memchr(bytes.data() + copied, 0, count))) {
            text.assign(bytes.data(), static_cast<Size>(terminator - bytes.data()));
            return true;
        }

        copied += count;
    }

    return false;
}

bool dialog_edit_focused(void* edit) noexcept {
    bool focused = false;
    return read_native_field(edit, Dxut::edit_focused, focused) && focused;
}

bool read_dialog_view(const Session& session, void* owner, DialogView& view) noexcept {
    void* current = nullptr;

    if (!owner || !read_native_field(reinterpret_cast<void*>(session.module_base), DlR1::dialog_pointer_rva, current) || current != owner) {
        return false;
    }

    view = {};
    view.owner = owner;
    int x = 0, y = 0, width = 0, height = 0;
    BOOL active = FALSE;

    if (!read_native_field(owner, Dialog::device, view.device) || !read_native_field(owner, Dialog::x, x) || !read_native_field(owner, Dialog::y, y) ||
        !read_native_field(owner, Dialog::width, width) || !read_native_field(owner, Dialog::height, height) ||
        !read_native_field(owner, Dialog::button_height, view.button_height) || !read_native_field(owner, Dialog::gui, view.gui) ||
        !read_native_field(owner, Dialog::list, view.list) || !read_native_field(owner, Dialog::edit, view.edit) ||
        !read_native_field(owner, Dialog::active, active) || !read_native_field(owner, Dialog::style, view.style) ||
        !read_native_field(owner, Dialog::id, view.id) || !view.gui || !read_native_field(view.gui, Dxut::dialog_caption_height, view.caption_height)) {
        return false;
    }

    view.active = active != FALSE;
    void* fonts = nullptr;

    if (read_native_field(reinterpret_cast<void*>(session.module_base), DlR1::fonts_pointer_rva, fonts)) {
        read_native_field(fonts, 4, view.body_font);
    }

    void* chat_input = nullptr;
    view.obscured = !read_native_field(reinterpret_cast<void*>(session.module_base), DlR1::input_pointer_rva, chat_input) || input_enabled(chat_input);
    void* scoreboard = nullptr;
    BOOL scoreboard_enabled = FALSE;

    if (!read_native_field(reinterpret_cast<void*>(session.module_base), DlR1::scoreboard_pointer_rva, scoreboard) ||
        (scoreboard && !read_native_field(scoreboard, 0, scoreboard_enabled))) {
        view.obscured = true;
    } else {
        view.obscured |= scoreboard_enabled != FALSE;
    }

    view.rect = {x, y, x + width, y + height};

    if (view.edit && !read_native_field(view.edit, Dxut::control_height, view.edit_height)) {
        return false;
    }

    if (view.list && (view.style == 2 || view.style >= 4)) {
        if (!read_native_field(view.list, Dxut::list_text_rect, view.list_text_rect) || !read_native_field(owner, Dialog::column_widths, view.column_widths)) {
            return false;
        }

        OffsetRect(&view.list_text_rect, x, y + view.caption_height);
        view.selected_row = reinterpret_cast<int(__thiscall*)(void*, int)>(session.module_base + DlR1::dialog_list_selected_rva)(view.list, -1);
    }

    return true;
}

bool read_dialog_font_info(const Session& session, void* font, FontInfo& info) noexcept {
    return read_font_info(session, font, info) && info.metrics.tmHeight > 0 && info.metrics.tmHeight <= 128;
}

bool read_dialog_font(const Session& session, void* gui, unsigned index, void*& font) noexcept {
    if (!gui || index > 16) {
        return false;
    }

    const auto node = reinterpret_cast<void*(__thiscall*)(void*, unsigned)>(session.module_base + DlR1::dialog_font_node_rva)(gui, index);
    return read_native_field(node, Dxut::font_node_font, font) && font;
}

bool apply_dialog_layout(const Session& session, const DialogView& view, const UnicodeDialog::DialogLayout& layout) noexcept {
    if (!write_native_field(view.owner, Dialog::width, layout.width) || !write_native_field(view.owner, Dialog::height, layout.height) ||
        !write_native_field(view.owner, Dialog::button_width, layout.button_width) ||
        !write_native_field(view.owner, Dialog::body_height, layout.body_height) ||
        !write_native_field(view.owner, Dialog::column_widths, layout.column_widths)) {
        return false;
    }

    void* controls = nullptr;
    int count = 0;

    if (!read_native_field(view.gui, Dxut::dialog_controls, controls) || !read_native_field(view.gui, Dxut::dialog_control_count, count) || count < 0 ||
        count > 128) {
        return false;
    }

    for (int i = 0; i < count; ++i) {
        void* control = nullptr;
        int id = 0;

        if (!read_native_field(controls, i * sizeof(void*), control) || !read_native_field(control, Dxut::control_id, id)) {
            return false;
        }

        if ((id == 20 || id == 21) && !write_native_field(control, Dxut::control_width, layout.button_width)) {
            return false;
        }
    }

    if (view.style == 2 || view.style >= 4) {
        const int header = layout.header_height;
        const int width = layout.width - 10;
        const int height = std::max(1, layout.height - view.caption_height - view.button_height - header - 15);
        const int x = 5, y = header + 5;
        std::array<int, 3> columns{layout.column_widths[0], layout.column_widths[1], layout.column_widths[2]};

        if (!write_native_field(view.list, Dxut::control_x, x) || !write_native_field(view.list, Dxut::control_y, y) ||
            !write_native_field(view.list, Dxut::control_width, width) || !write_native_field(view.list, Dxut::control_height, height) ||
            !write_native_field(view.list, Dxut::list_columns, columns)) {
            return false;
        }

        reinterpret_cast<void(__thiscall*)(void*)>(session.module_base + DlR1::dialog_list_recalc_rva)(view.list);
    }

    return true;
}

bool synchronize_dialog_rows(
    const Session&, const DialogView& view, const std::vector<std::vector<std::string>>& rows, const std::vector<std::string>& headers) noexcept {
    for (Size row = 0; row < rows.size(); ++row) {
        void* item = original_list_item(view.list, static_cast<int>(row));

        if (!item) {
            return false;
        }

        for (Size column = 0; column < rows[row].size(); ++column) {
            const auto& bytes = rows[row][column];
            const Size capacity = column ? 129 : 257;
            const UPtr offset = column ? Dialog::extra_columns + (column - 1) * 129 : 0;

            if (bytes.size() >= capacity) {
                return false;
            }

            std::array<char, 257> storage{};
            std::memcpy(storage.data(), bytes.data(), bytes.size());
            SIZE_T written = 0;

            if (!WriteProcessMemory(GetCurrentProcess(), static_cast<U8*>(item) + offset, storage.data(), capacity, &written) || written != capacity) {
                return false;
            }
        }
    }

    for (Size i = 0; i < headers.size(); ++i) {
        std::array<char, 129> title{};
        std::memcpy(title.data(), headers[i].data(), headers[i].size());

        if (!write_native_field(view.owner, Dialog::headers + i * 129, title)) {
            return false;
        }
    }

    return true;
}

static void __fastcall dialog_show_hook(
    void* owner, void*, int id, int style, const char* caption, const char* body, const char* button1, const char* button2, BOOL server_side) noexcept {
    auto& session = *active_session;

    try {
        UnicodeDialog::DialogRequest request{owner, id, style, server_side != FALSE};
        DialogView view;

        if (session.hooks_are_active.load(std::memory_order_acquire) && session.dialog && read_dialog_view(session, owner, view) &&
            copy_dialog_text(caption, 64, request.caption) && copy_dialog_text(body, 4095, request.body) && copy_dialog_text(button1, 255, request.button1) &&
            copy_dialog_text(button2, 255, request.button2)) {
            UnicodeDialog::Model model;

            if (UnicodeDialog::Model::capture(request, model) && session.dialog->capture(std::move(request))) {
                // Native parsing uses bounded placeholders. Owned cells are copied back
                // afterwards, avoiding legacy 129/256-byte stack copies and byte splits.
                std::string placeholder;
                const auto add_row = [&](const std::vector<std::string>& row) {
                    if (!placeholder.empty()) {
                        placeholder.push_back('\n');
                    }

                    for (Size column = 0; column < row.size(); ++column) {
                        if (column) {
                            placeholder.push_back('\t');
                        }

                        placeholder.push_back('x');
                    }
                };

                if (!model.headers.empty()) {
                    add_row(model.headers);
                }

                for (const auto& row : model.rows) {
                    add_row(row);
                }

                DialogDispatch dispatch{owner, true};
                DialogScope scope(dispatch);
                original_dialog_show(owner, id, style, caption, style == 2 || style >= 4 ? placeholder.c_str() : body, button1, button2, server_side);
                session.dialog->shown(owner);
                return;
            }
        }
    } catch (...) {
        Logger::write(Logger::Level::warning, "Dialog", "UTF-8 dialog capture unavailable, native dialog retained.");
    }

    if (session.dialog) {
        if (session.dialog->owns(owner)) {
            session.dialog->hidden(owner);
        }
    }

    original_dialog_show(owner, id, style, caption, body, button1, button2, server_side);
}

static void __fastcall dialog_hide_hook(void* owner, void*) noexcept {
    if (active_session->dialog) {
        active_session->dialog->hidden(owner);
    }

    original_dialog_hide(owner);
}

static void __fastcall dialog_draw_hook(void* owner, void*) noexcept {
    DialogDispatch dispatch{owner, false, true};
    DialogScope scope(dispatch);
    original_dialog_draw(owner);
}

static void __fastcall dialog_recalc_hook(void* owner, void*) noexcept {
    auto& session = *active_session;

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.dialog && session.dialog->owns(owner)) {
        UnicodeDialog::DialogLayout layout;
        DialogView view;

        if (session.dialog->layout(layout) && read_dialog_view(session, owner, view)) {
            apply_dialog_layout(session, view, layout);
        }
    }

    original_dialog_recalc(owner);
}

static int WINAPI dialog_font_hook(void* font, void* sprite, const char* bytes, int count, RECT* rect, DWORD flags, DWORD color) noexcept {
    if (dialog_is_scoped() && rect && !dialog_dispatch->response) {
        DialogTextDraw draw{font, sprite, bytes, count, *rect, flags, color};
        draw.body = dialog_dispatch->showing && (flags & DT_EXPANDTABS) && !(flags & DT_SINGLELINE);
        int height = 0, width = 0;

        if (active_session->dialog->text(draw, height, &width)) {
            if (flags & DT_CALCRECT) {
                rect->right = rect->left + width;
                rect->bottom = rect->top + height;
            }

            return height;
        }
    }

    return original_font_draw(font, sprite, bytes, count, rect, flags, color);
}

static int __fastcall dialog_width_hook(void* owner, void*, const char* bytes) noexcept {
    auto& session = *active_session;

    if (session.dialog && session.dialog->owns(owner)) {
        DialogView view;
        void* font = nullptr;
        int height = 0, width = 0;

        if (read_dialog_view(session, owner, view) && read_dialog_font(session, view.gui, 1, font) &&
            session.dialog->text({font, nullptr, bytes, -1, {}, DT_CALCRECT | DT_SINGLELINE, 0xffffffff}, height, &width)) {
            return width;
        }

        return 0; // Never send owned cells through the native 129-byte stack copy.
    }

    return original_dialog_width(owner, bytes);
}

static const char* __fastcall dialog_edit_text_hook(void* edit, void*) noexcept {
    if (dialog_is_scoped() && dialog_dispatch->response) {
        DialogView view;

        if (read_dialog_view(*active_session, dialog_dispatch->owner, view) && view.edit == edit) {
            return dialog_dispatch->response->bytes.c_str();
        }
    }

    return original_edit_text(edit);
}

static void* __fastcall dialog_list_item_hook(void* list, void*, int index) noexcept {
    if (dialog_is_scoped() && dialog_dispatch->response && dialog_dispatch->response->selected_row == index) {
        DialogView view;

        if (read_dialog_view(*active_session, dialog_dispatch->owner, view) && view.list == list) {
            std::memcpy(dialog_dispatch->item.data(), dialog_dispatch->response->bytes.c_str(), dialog_dispatch->response->bytes.size() + 1);
            return dialog_dispatch->item.data();
        }
    }

    return original_list_item(list, index);
}

static void __fastcall dialog_close_hook(void* owner, void*, char button) noexcept {
    auto& session = *active_session;

    if (!session.dialog || !session.dialog->owns(owner)) {
        original_dialog_close(owner, button);
        return;
    }

    UnicodeDialog::DialogResponse response;

    if (!session.dialog->response(button, response)) {
        return;
    }

    DialogDispatch dispatch{owner, false, false, &response};
    DialogScope scope(dispatch);
    original_dialog_close(owner, button);
}

void close_dialog(void* owner, char button) {
    dialog_close_hook(owner, nullptr, button);
}

static void __fastcall dialog_edit_render_hook(void* edit, void*, IDirect3DDevice9* device, float elapsed) noexcept {
    if (active_session->dialog && active_session->dialog->render(edit, device, elapsed)) {
        return;
    }

    original_dialog_edit_render(edit, device, elapsed);
}

bool dialog_sites_match(HMODULE module) noexcept {

    for (const auto& site : DlR1::dialog_sites) {
        if (!matches_live_bytes(module, site.rva, site.bytes)) {
            return false;
        }
    }

    return matches_live_bytes(module, little_draw_rva, little_draw_bytes);
}

bool draw_owned_dialog_text(void* fonts, void* sprite, const char* text, RECT rect, int flags, DWORD color, BOOL shadow) noexcept {
    if (!dialog_is_scoped() || !dialog_dispatch->drawing) {
        return false;
    }

    void* font = nullptr;
    int height = 0;

    if (!read_native_field(fonts, 4, font)) {
        return false;
    }

    DialogTextDraw draw{font, sprite, text, -1, rect, static_cast<DWORD>(flags), color, shadow != FALSE, (flags & DT_EXPANDTABS) != 0};
    return active_session->dialog->text(draw, height);
}

static void __fastcall extension_dialog_body_hook(
    SAMP::CFonts* fonts, void*, ID3DXSprite* sprite, const char* text, RECT rect, int flags, DWORD color, BOOL shadow) noexcept {
    if (!draw_owned_dialog_text(fonts, sprite, text, rect, flags, color, shadow)) {
        original_extension_dialog_body(fonts, sprite, text, rect, flags, color, shadow);
    }
}

static bool extension_dialog_sites_match(HMODULE module) noexcept {
    auto entry = Extension136::dialog_entry_bytes;
    const auto handler = reinterpret_cast<UPtr>(module) + Extension136::exception_handler_rva;
    std::memcpy(entry.data() + 6, &handler, sizeof(handler));
    return matches_live_bytes(module, Extension136::dialog_body_rva, entry);
}

void register_dialog_hooks(Session& session, HookSet& hooks) {
    if (!session.features.dialog) {
        return;
    }

    const Size start = hooks.count;
    const std::array bindings = {
        HookBinding{DlR1::dialog_show_rva, reinterpret_cast<void*>(&dialog_show_hook), reinterpret_cast<void**>(&original_dialog_show)},
        HookBinding{DlR1::dialog_hide_rva, reinterpret_cast<void*>(&dialog_hide_hook), reinterpret_cast<void**>(&original_dialog_hide)},
        HookBinding{DlR1::dialog_draw_rva, reinterpret_cast<void*>(&dialog_draw_hook), reinterpret_cast<void**>(&original_dialog_draw)},
        HookBinding{DlR1::dialog_recalc_rva, reinterpret_cast<void*>(&dialog_recalc_hook), reinterpret_cast<void**>(&original_dialog_recalc)},
        HookBinding{DlR1::dialog_close_rva, reinterpret_cast<void*>(&dialog_close_hook), reinterpret_cast<void**>(&original_dialog_close)},
        HookBinding{DlR1::dialog_width_rva, reinterpret_cast<void*>(&dialog_width_hook), reinterpret_cast<void**>(&original_dialog_width)},
        HookBinding{DlR1::dialog_font_rva, reinterpret_cast<void*>(&dialog_font_hook), reinterpret_cast<void**>(&original_font_draw)},
        HookBinding{DlR1::dialog_edit_text_rva, reinterpret_cast<void*>(&dialog_edit_text_hook), reinterpret_cast<void**>(&original_edit_text)},
        HookBinding{DlR1::dialog_list_item_rva, reinterpret_cast<void*>(&dialog_list_item_hook), reinterpret_cast<void**>(&original_list_item)},
        HookBinding{DlR1::dialog_edit_render_rva, reinterpret_cast<void*>(&dialog_edit_render_hook), reinterpret_cast<void**>(&original_dialog_edit_render)},
    };

    for (const auto& binding : bindings) {
        if (!hooks.create(session, binding)) {
            hooks.rollback(session, start);
            session.features.dialog = false;
            return;
        }
    }
}

void register_extension_dialog_hooks(Session& session, HookSet& hooks) {
    if (!session.features.dialog) {
        return;
    }

    ModuleReference reference;

    if (!GetModuleHandleExW(0, L"samp.asi", &reference.module) || !file_hash_matches(reference.module, verified_extension_hash) ||
        !extension_dialog_sites_match(reference.module)) {
        return;
    }

    HMODULE pinned = nullptr;

    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(reference.module), &pinned)) {
        return;
    }

    const auto address = reinterpret_cast<UPtr>(pinned) + Extension136::dialog_body_rva;

    if (hooks.create(
            session,
            {0,
                reinterpret_cast<void*>(&extension_dialog_body_hook),
                reinterpret_cast<void**>(&original_extension_dialog_body),
                reinterpret_cast<void*>(address)})) {
        pinned_extension_module = pinned;
        Logger::write(Logger::Level::info, "Dialog", "Verified client extension (1.0.0.136) body hook prepared.");
    } else {
        Logger::write(Logger::Level::warning, "Dialog", "Client extension body hook unavailable; original drawing retained.");
    }
}

} // namespace SAVi::Client

#if defined(SAVI_BUILD_TESTS)
#include "client_test_access.hpp"

namespace SAVi::Fixtures {
bool extension_dialog_sites_match(HMODULE module) noexcept {
    return Client::extension_dialog_sites_match(module);
}
LabelDraw exchange_dialog_body(LabelDraw replacement) noexcept {
    const auto previous = Client::original_extension_dialog_body;
    Client::original_extension_dialog_body = replacement;
    return previous;
}
void draw_dialog_body(SAMP::CFonts* fonts, ID3DXSprite* sprite, const char* text, RECT rect, int flags, DWORD color, BOOL shadow) noexcept {
    Client::extension_dialog_body_hook(fonts, nullptr, sprite, text, rect, flags, color, shadow);
}

} // namespace SAVi::Fixtures
#endif
