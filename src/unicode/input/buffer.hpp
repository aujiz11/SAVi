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

#include "unicode/text.hpp"
#include <array>

namespace SAVi::UnicodeInput {

using Unicode::TextStatus;

class InputBuffer {
    public:
    explicit InputBuffer(Size limit) noexcept : edit_(limit) {}

    const std::wstring& text() const noexcept {
        return edit_.text();
    }

    Size caret() const noexcept {
        return edit_.caret();
    }

    Size anchor() const noexcept {
        return edit_.anchor();
    }

    void select(Size caret, Size anchor) noexcept {
        edit_.select(caret, anchor);
    }

    TextStatus replace(std::wstring_view text) noexcept {
        return edit_.replace(text);
    }

    TextStatus assign(std::wstring_view text) noexcept {
        return edit_.assign(text);
    }

    void erase(bool backward) noexcept {
        edit_.erase(backward);
    }

    void move(bool backward, bool extend, bool word = false) noexcept {
        edit_.move(backward, extend, word);
    }

    TextStatus begin_edit() noexcept {
        return edit_.begin_edit();
    }

    void finish_edit() noexcept {
        edit_.finish_edit();
    }

    void cancel_edit() noexcept {
        edit_.cancel_edit();
    }

    void remember();
    void recall(bool backward);

    private:
    Unicode::EditBuffer edit_;
    std::array<std::wstring, 10> history_;
    Size history_size_ = 0;
    Size recall_index_ = 0;
    std::wstring saved_draft_;
};

} // namespace SAVi::UnicodeInput
