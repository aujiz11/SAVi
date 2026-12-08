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

#include "client/chat.hpp"

#include "client/internal.hpp"
#include "client/profiles.hpp"
#include "common/scope_exit.hpp"

#include "unicode/chat/feature.hpp"
#include "client/drawing.hpp"
#include "samp/CChat.h"
#include "samp/CFonts.h"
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

using NativeChatRow = SAMP::CChat::ChatEntry;
static_assert(std::is_trivially_copyable_v<NativeChatRow> && std::has_unique_object_representations_v<NativeChatRow>);
static_assert(sizeof(NativeChatRow) == 0xfc && offsetof(NativeChatRow, m_nType) == 0xf0);
static_assert(offsetof(NativeChatRow, unused) == offsetof(NativeChatRow, m_szText) + sizeof(NativeChatRow::m_szText));
static_assert(offsetof(SAMP::CChat, m_entry) == 0x132);
static_assert(offsetof(SAMP::CChat, m_pScrollbar) == 0x11e && offsetof(SAMP::CChat, m_nWindowBottom) == 0x12e);
static_assert(offsetof(SAMP::CChat, m_pFontRenderer) == 0x63a2 && offsetof(SAMP::CChat, m_pTextSprite) == 0x63a6);
static_assert(offsetof(SAMP::CChat, m_nCharHeight) == 0x63e2 && offsetof(SAMP::CChat, m_nTimestampWidth) == 0x63e6);
static_assert(offsetof(SAMP::CChat, m_nMode) == 8 && offsetof(SAMP::CChat, m_bTimestamps) == 0xc);
static_assert(offsetof(SAMP::CFonts, m_pFont) == 0 && offsetof(SAMP::CFonts, m_pLittleFont) == 4);
static_assert(sizeof(SAMP::CRect) == sizeof(RECT) && std::is_trivially_copyable_v<SAMP::CRect>);
static_assert(sizeof(ChatRow) == sizeof(NativeChatRow));
static_assert(sizeof(ChatSnapshot) == sizeof(SAMP::CChat::m_entry));

using NativeChatAdd = void(__thiscall*)(SAMP::CChat*, int, const char*, const char*, DWORD, DWORD);
using NativeChatRender = void(__thiscall*)(SAMP::CChat*);
using NativeChatMessage = void(__thiscall*)(SAMP::CChat*, DWORD, const char*);
static NativeChatAdd original_chat_add = nullptr;
static NativeChatRender original_chat_render = nullptr;
static NativeChatMessage original_chat_message = nullptr;
template <class T>
static T row_value(const ChatRow& row, Size offset) noexcept {
    T value{};
    std::memcpy(&value, row.storage.data() + offset, sizeof(value));
    return value;
}

int ChatRow::type() const noexcept {
    return row_value<int>(*this, offsetof(NativeChatRow, m_nType));
}

DWORD ChatRow::text_color() const noexcept {
    return row_value<DWORD>(*this, offsetof(NativeChatRow, m_textColor));
}

DWORD ChatRow::prefix_color() const noexcept {
    return row_value<DWORD>(*this, offsetof(NativeChatRow, m_prefixColor));
}

I32 ChatRow::timestamp() const noexcept {
    return row_value<I32>(*this, offsetof(NativeChatRow, m_timestamp));
}

const char* ChatRow::prefix() const noexcept {
    return reinterpret_cast<const char*>(storage.data()) + offsetof(NativeChatRow, m_szPrefix);
}

const char* ChatRow::text() const noexcept {
    return reinterpret_cast<const char*>(storage.data()) + offsetof(NativeChatRow, m_szText);
}

bool matches_native_chat_insertion(
    const Client::ChatSnapshot& native_before,
    const Client::ChatSnapshot& native_after,
    const ChatInsertionMetadata& insertion,
    std::string_view text_bytes,
    std::string_view prefix_bytes) {
    bool insertion_matches = true;

    for (Size i = 0; i < native_after.size() - insertion.native_row_count; ++i) {
        insertion_matches &= chat_rows_match(native_after[i], native_before[i + insertion.native_row_count]);
    }

    for (Size i = native_after.size() - insertion.native_row_count; i < native_after.size(); ++i) {
        insertion_matches &= native_after[i].type() == insertion.entry_type && native_after[i].text_color() == insertion.text_color &&
            native_after[i].prefix_color() == insertion.prefix_color;
    }

    std::string_view first_text_bytes, last_text_bytes;
    const auto& first_inserted_row = native_after[native_after.size() - insertion.native_row_count];
    const auto& last_inserted_row = native_after.back();
    insertion_matches &= Client::view_chat_row_text(first_inserted_row, first_text_bytes) && Client::view_chat_row_text(last_inserted_row, last_text_bytes);

    if (insertion.native_row_count == 1) {
        insertion_matches &= first_text_bytes == text_bytes.substr(0, chat_text_byte_limit);
    } else {
        Size split_byte_index = native_chat_split_byte;

        while (split_byte_index && text_bytes[split_byte_index] != ' ') {
            --split_byte_index;
        }

        const bool uses_hard_split = native_chat_split_byte - split_byte_index > native_split_space_tolerance;

        if (uses_hard_split) {
            split_byte_index = native_chat_split_byte;
        }

        insertion_matches &= first_text_bytes == text_bytes.substr(0, split_byte_index) &&
            last_text_bytes == text_bytes.substr(split_byte_index + (uses_hard_split ? 0 : 1)) && last_inserted_row.prefix()[0] == 0;
    }

    std::string_view stored_prefix;
    insertion_matches &= view_chat_prefix(first_inserted_row, stored_prefix) && stored_prefix == (insertion.has_prefix ? std::string(prefix_bytes) + ":" : "");
    return insertion_matches;
}

bool chat_rows_match(const ChatRow& left, const ChatRow& right) noexcept {
    return left.storage == right.storage;
}

bool chat_history_matches(const ChatSnapshot& left, const ChatSnapshot& right) noexcept {
    return std::equal(left.begin(), left.end(), right.begin(), chat_rows_match);
}

bool view_chat_prefix(const ChatRow& row, std::string_view& result) noexcept {
    const char* end = static_cast<const char*>(std::memchr(row.prefix(), 0, sizeof(NativeChatRow::m_szPrefix)));

    if (!end) {
        return false;
    }

    result = {row.prefix(), static_cast<Size>(end - row.prefix())};
    return true;
}

bool view_chat_row_text(const ChatRow& row, std::string_view& result) noexcept {
    const auto* text = row.text();
    // Native player-chat suffixes can occupy the reserved bytes before m_nType.
    const auto limit = row.type() == 2 ? offsetof(NativeChatRow, m_nType) - offsetof(NativeChatRow, m_szText) : chat_text_byte_limit + 1;
    const auto* end = static_cast<const char*>(std::memchr(text, 0, limit));

    if (!end) {
        return false;
    }

    result = {text, static_cast<Size>(end - text)};
    return true;
}

bool read_chat_viewport(void* native_chat, ChatViewport& viewport) noexcept {
    const auto* chat_address = native_chat;

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_nPageSize), viewport.visible_row_count) || viewport.visible_row_count < 10 ||
        viewport.visible_row_count > native_chat_row_limit) {
        return false;
    }

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_nMode), viewport.mode) || viewport.mode < 1 || viewport.mode > 2) {
        return false;
    }

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_bTimestamps), viewport.timestamps_enabled)) {
        return false;
    }

    CDXUTScrollBar* scrollbar = nullptr;

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_pScrollbar), scrollbar) || !scrollbar) {
        return false;
    }

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_pFontRenderer), viewport.fonts) || !viewport.fonts) {
        return false;
    }

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_pTextSprite), viewport.sprite) || !viewport.sprite) {
        return false;
    }

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_nCharHeight), viewport.line_height_px) || viewport.line_height_px < 1 ||
        viewport.line_height_px > 128) {
        return false;
    }

    if (!read_native_field(chat_address, offsetof(SAMP::CChat, m_nTimestampWidth), viewport.timestamp_width_px)) {
        return false;
    }

    if (!read_native_field(scrollbar, scrollbar_position_offset, viewport.first_visible_row)) {
        return false;
    }

    return viewport.first_visible_row >= 1 && viewport.first_visible_row + viewport.visible_row_count <= native_chat_row_limit;
}

bool read_chat_font(const Session& session, void* fonts, FontInfo& info) noexcept {
    SAMP::CFont* font = nullptr;

    if (!read_native_field(fonts, offsetof(SAMP::CFonts, m_pFont), font)) {
        return false;
    }

    if (!read_font_info(session, font, info)) {
        return false;
    }

    const auto& metrics = info.metrics;
    const LONG em_height_px = metrics.tmHeight - metrics.tmInternalLeading;

    if (em_height_px <= 0 || em_height_px > 128 || metrics.tmAscent <= 0 || metrics.tmAscent > metrics.tmHeight) {
        return false;
    }

    return true;
}

bool read_chat_screen_width(int& screen_width_px) noexcept {
    return read_native_field(GetModuleHandleW(nullptr), gta_screen_width_rva, screen_width_px);
}

bool read_chat_history(void* owner, ChatSnapshot& snapshot) noexcept {
    return read_native_field(owner, offsetof(SAMP::CChat, m_entry), snapshot);
}

bool copy_chat_text(const char* source, std::array<char, 256>& storage, std::string_view& text) noexcept {
    return copy_native_string(source, storage, text);
}

bool copy_chat_prefix(const char* source, std::array<char, 25>& storage, std::string_view& text) noexcept {
    return copy_native_string(source, storage, text);
}

void insert_chat(const ChatInsertion& insertion) noexcept {
    original_chat_add(
        static_cast<SAMP::CChat*>(insertion.owner), insertion.entry_type, insertion.text, insertion.prefix, insertion.text_color, insertion.prefix_color);
}

void prepare_long_chat(void* owner, DWORD color, char* text) {
    using PrepareMessage = int(__cdecl*)(char*, int);
    reinterpret_cast<PrepareMessage>(active_session->module_base + chat_prepare_rva)(text, static_cast<int>(chat_capture_byte_limit));
    auto* chat = static_cast<SAMP::CChat*>(owner);
    chat->FilterOutInvalidChars(text);
    chat->AddEntry(SAMP::CChat::ENTRY_TYPE_INFO, text, nullptr, (color >> 8) | 0xff000000, 0);
}

bool measure_chat_prefix(const ChatViewport& viewport, const ChatRow& row, int& width) {
    using Measure = INT(WINAPI*)(void*, void*, const char*, INT, RECT*, DWORD, DWORD);
    RECT rect{};
    SAMP::CFont* font = nullptr;

    if (!read_native_field(viewport.fonts, offsetof(SAMP::CFonts, m_pFont), font) || !font) {
        return false;
    }

    if (!vtable_method<Measure>(font, 14)(font, nullptr, row.prefix(), -1, &rect, DT_CALCRECT, 0xff000000)) {
        return false;
    }

    width = rect.right - rect.left;
    return true;
}

void draw_native_chat_row(void* owner, const ChatViewport& viewport, const ChatRow& row, const std::string& timestamp, int prefix_width, RECT rect) {
    auto* chat = static_cast<SAMP::CChat*>(owner);
    auto draw = [&](const char* text, DWORD color) {
        chat->RenderEntry(text, SAMP::CRect(rect.left, rect.top, rect.right, rect.bottom), color);
    };

    if (!timestamp.empty()) {
        draw(timestamp.c_str(), row.text_color());
        rect.left = viewport.timestamp_width_px + 50;
    }

    if (row.type() == 2 && row.prefix()[0]) {
        draw(row.prefix(), row.prefix_color());
        rect.left += prefix_width + 5;
    }

    draw(row.text(), row.text_color());
}

void write_chat_bottom(void* owner, LONG bottom) noexcept {
    SIZE_T bytes_written = 0;
    const BOOL written =
        WriteProcessMemory(GetCurrentProcess(), static_cast<char*>(owner) + offsetof(SAMP::CChat, m_nWindowBottom), &bottom, sizeof(bottom), &bytes_written);
    static Logger::OnceNotice notice;

    if (!written) {
        notice.write_code(Logger::Level::warning, "Chat", "WriteProcessMemory(chat window bottom)", GetLastError());
    } else if (bytes_written != sizeof(bottom)) {
        notice.write(Logger::Level::warning, "Chat", "Chat window bottom write was incomplete.");
    }
}

static void __fastcall chat_add_hook(SAMP::CChat* chat, void*, int type, const char* text, const char* prefix, DWORD color, DWORD prefix_color) noexcept {
    auto& session = *active_session;

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.chat) {
        session.chat->add({chat, type, text, prefix, color, prefix_color});
    } else {
        original_chat_add(chat, type, text, prefix, color, prefix_color);
    }
}

static void __fastcall chat_render_hook(SAMP::CChat* chat, void*) noexcept {
    auto& session = *active_session;
    const auto caller = reinterpret_cast<UPtr>(_ReturnAddress());

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.features.chat &&
        (caller == session.module_base + chat_cached_return_rva || caller == session.module_base + chat_direct_return_rva) && session.chat &&
        session.chat->draw(chat) == UnicodeChat::DrawResult::suppress_native_draw) {
        return;
    }

    original_chat_render(chat);
}

static void __fastcall chat_message_hook(SAMP::CChat* chat, void*, DWORD color, const char* text) noexcept {
    auto& session = *active_session;
    std::array<char, 256> copy{};
    std::string_view bytes;
    // Validation/preparation follows the existing long-message bridge, independent of input.

    if (session.hooks_are_active.load(std::memory_order_acquire) && session.long_messages && session.chat && session.chat->long_message(chat, color, text)) {
        return;
    }

    original_chat_message(chat, color, text);
}

void register_chat_hooks(Session& session, HookSet& hooks) {
    if (!session.features.chat) {
        return;
    }

    const auto start = hooks.count;

    if (!hooks.create(session, {chat_add_rva, reinterpret_cast<void*>(&chat_add_hook), reinterpret_cast<void**>(&original_chat_add)}) ||
        !hooks.create(session, {chat_render_rva, reinterpret_cast<void*>(&chat_render_hook), reinterpret_cast<void**>(&original_chat_render)})) {
        hooks.rollback(session, start);
        session.features.chat = false;
    }

    if (session.features.chat && session.long_messages &&
        !hooks.create(session, {chat_message_rva, reinterpret_cast<void*>(&chat_message_hook), reinterpret_cast<void**>(&original_chat_message)})) {
        session.long_messages = false;
    }
}

} // namespace SAVi::Client
