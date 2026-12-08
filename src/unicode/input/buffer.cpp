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

#include "unicode/input/buffer.hpp"

#include <algorithm>

namespace SAVi::UnicodeInput {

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

} // namespace SAVi::UnicodeInput
