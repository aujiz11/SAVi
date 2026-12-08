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
#include <windows.h>
#include <array>
#include <string>
#include <string_view>

namespace SAVi::Client {

struct Session;
struct FontInfo;

inline constexpr Size native_chat_row_limit = 100;
inline constexpr Size chat_text_byte_limit = 144;
inline constexpr Size chat_capture_byte_limit = 255;
inline constexpr Size chat_prefix_byte_limit = 24;
inline constexpr Size native_chat_split_byte = 72;
inline constexpr Size native_split_space_tolerance = 12;

// Lossless owned object representation, including native reserved anchor bytes
struct ChatRow {
    std::array<std::byte, 0xfc> storage{};

    int type() const noexcept;
    DWORD text_color() const noexcept;
    DWORD prefix_color() const noexcept;
    I32 timestamp() const noexcept;
    const char* prefix() const noexcept;
    const char* text() const noexcept;
};

using ChatSnapshot = std::array<ChatRow, native_chat_row_limit>;
struct ChatInsertion {
    void* owner;
    int entry_type;
    const char* text;
    const char* prefix;
    DWORD text_color;
    DWORD prefix_color;
};

struct ChatViewport {
    DWORD visible_row_count = 0;
    int mode = 0;
    bool timestamps_enabled = false;
    void* fonts = nullptr;
    void* sprite = nullptr;
    int line_height_px = 0;
    int timestamp_width_px = 0;
    int first_visible_row = 0;
};

struct ChatInsertionMetadata {
    int entry_type;
    DWORD text_color;
    DWORD prefix_color;
    bool has_prefix;
    Size native_row_count;
};

bool matches_native_chat_insertion(
    const Client::ChatSnapshot& before,
    const Client::ChatSnapshot& after,
    const ChatInsertionMetadata& insertion,
    std::string_view text,
    std::string_view prefix);

bool chat_rows_match(const ChatRow& left, const ChatRow& right) noexcept;
bool chat_history_matches(const ChatSnapshot& left, const ChatSnapshot& right) noexcept;
bool view_chat_row_text(const ChatRow& row, std::string_view& result) noexcept;
bool view_chat_prefix(const ChatRow& row, std::string_view& result) noexcept;

bool read_chat_history(void* owner, ChatSnapshot& snapshot) noexcept;
bool read_chat_viewport(void* owner, ChatViewport& viewport) noexcept;
bool read_chat_font(const Session& session, void* fonts, FontInfo& info) noexcept;
bool read_chat_screen_width(int& screen_width_px) noexcept;
bool copy_chat_text(const char* source, std::array<char, 256>& storage, std::string_view& text) noexcept;
bool copy_chat_prefix(const char* source, std::array<char, 25>& storage, std::string_view& text) noexcept;
void insert_chat(const ChatInsertion& insertion) noexcept;
void prepare_long_chat(void* owner, DWORD color, char* text);
bool measure_chat_prefix(const ChatViewport& viewport, const ChatRow& row, int& width);
void draw_native_chat_row(void* owner, const ChatViewport& viewport, const ChatRow& row, const std::string& timestamp, int prefix_width, RECT rect);
void write_chat_bottom(void* owner, LONG bottom) noexcept;

} // namespace SAVi::Client
