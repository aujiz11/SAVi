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
#include <d3d9.h>
#include <array>
#include <string>
#include <vector>

namespace SAVi::UnicodeDialog {
struct DialogRequest;
struct DialogLayout;
struct DialogResponse;
} // namespace SAVi::UnicodeDialog

namespace SAVi::Client {

struct Session;
struct FontInfo;

struct DialogView {
    void* owner = nullptr;
    void* gui = nullptr;
    void* edit = nullptr;
    void* list = nullptr;
    void* body_font = nullptr;
    IDirect3DDevice9* device = nullptr;
    RECT rect{};
    int caption_height = 0;
    int button_height = 0;
    int edit_height = 0;
    RECT list_text_rect{};
    std::array<int, 4> column_widths{};
    int selected_row = -1;
    int id = -1;
    int style = 0;
    bool active = false;
    bool obscured = false;
};

struct DialogTextDraw {
    void* font = nullptr;
    void* sprite = nullptr;
    const char* text = nullptr;
    int count = -1;
    RECT rect{};
    DWORD flags = 0;
    DWORD color = 0xffffffff;
    bool shadow = false;
    bool body = false;
};

bool read_dialog_view(const Session& session, void* owner, DialogView& view) noexcept;
bool dialog_edit_focused(void* edit) noexcept;
bool read_dialog_font_info(const Session& session, void* font, FontInfo& info) noexcept;
bool read_dialog_font(const Session& session, void* gui, unsigned index, void*& font) noexcept;
bool copy_dialog_text(const char* source, Size limit, std::string& text);
bool apply_dialog_layout(const Session& session, const DialogView& view, const UnicodeDialog::DialogLayout& layout) noexcept;
bool synchronize_dialog_rows(
    const Session& session, const DialogView& view, const std::vector<std::vector<std::string>>& rows, const std::vector<std::string>& headers) noexcept;
void close_dialog(void* owner, char button);

} // namespace SAVi::Client
