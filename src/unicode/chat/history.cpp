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

#include "unicode/chat/history.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace SAVi::UnicodeChat {

void reset_chat_history(ChatHistory& history, void* native_owner, const Client::ChatSnapshot& native_snapshot, Logger::OnceNotice& reset_notice) {
    const auto unicode_message_count =
        std::count_if(history.captured_messages.begin(), history.captured_messages.end(), [](const CapturedChatMessage& message) {
            return message.logical_text.has_value();
        });

    if (unicode_message_count != 0) {
        char diagnostic[192]{};
        std::snprintf(
            diagnostic,
            sizeof(diagnostic),
            "Native chat history changed, %zu owned Unicode message associations discarded.",
            static_cast<Size>(unicode_message_count));

        reset_notice.write(Logger::Level::warning, "Chat", diagnostic);
    }

    history.native_owner = native_owner;
    history.native_snapshot = native_snapshot;
    history.captured_messages.clear();
    history.native_row_count = native_snapshot.size();

    for (const auto& row : native_snapshot) {
        history.captured_messages.push_back({{row}, {}});
    }
}

void append_captured_message(ChatHistory& history, CapturedChatMessage message, const Client::ChatSnapshot& after) {
    history.native_row_count += message.native_rows.size();
    history.captured_messages.push_back(std::move(message));

    while (history.native_row_count > after.size()) {
        auto& oldest = history.captured_messages.front();
        oldest.native_rows.erase(oldest.native_rows.begin());

        --history.native_row_count;

        if (oldest.native_rows.empty()) {
            history.captured_messages.pop_front();
        }
    }

    history.native_snapshot = after;
}

} // namespace SAVi::UnicodeChat
