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

#include "client/chat.hpp"
#include "unicode/text.hpp"
#include "unicode/style.hpp"
#include "logger.hpp"
#include <deque>
#include <optional>
#include <vector>

namespace SAVi::UnicodeChat {

struct CapturedChatMessage {
    std::vector<Client::ChatRow> native_rows;
    std::optional<Unicode::StyledText> logical_text;
    Client::ChatRow first_row_header{};
    std::optional<Unicode::TextStyle> cached_wrap_style;
    std::vector<Unicode::StyledText> wrapped_lines;
    bool cached_timestamps_enabled = false;
};

struct ChatHistory {
    void* native_owner = nullptr;
    Client::ChatSnapshot native_snapshot{};
    std::deque<CapturedChatMessage> captured_messages;
    Size native_row_count = 0;
};

void append_captured_message(ChatHistory& history, CapturedChatMessage message, const Client::ChatSnapshot& after);
void reset_chat_history(ChatHistory& history, void* native_owner, const Client::ChatSnapshot& native_snapshot, Logger::OnceNotice& reset_notice);

} // namespace SAVi::UnicodeChat
