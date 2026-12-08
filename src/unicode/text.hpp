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

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace SAVi::Unicode {

inline constexpr Size max_input_bytes = 64 * 1024;

// Conversion results and styled text

enum class TextStatus {
    ready,
    invalid_bytes,
    embedded_nul,
    too_long,
    invalid_utf16,
    invalid_control,
    unavailable,
};

struct ColorSpan {
    U32 start = 0;
    U32 length = 0;
    U32 argb = 0;

    bool operator==(const ColorSpan&) const = default;
};

struct StyledText {
    std::wstring text;
    std::vector<ColorSpan> colors;
    bool has_non_ascii = false;

    bool operator==(const StyledText&) const = default;
};

struct TextResult {
    TextStatus status = TextStatus::unavailable;
    StyledText value;
};

struct Utf8Result {
    TextStatus status = TextStatus::unavailable;
    std::string bytes;
};

// Bounded conversion API

TextResult decode_text(std::string_view bytes, U32 default_argb, Size verified_limit) noexcept;
Utf8Result encode_text(std::wstring_view text, Size byte_limit) noexcept;

// Single-line editing and atomic checkpoints

class EditBuffer {
    public:
    explicit EditBuffer(Size limit) noexcept : byte_limit_(limit) {}

    const std::wstring& text() const noexcept {
        return text_;
    }

    Size caret() const noexcept {
        return caret_;
    }

    Size anchor() const noexcept {
        return anchor_;
    }

    void select(Size caret, Size anchor) noexcept;
    TextStatus replace(std::wstring_view insertion) noexcept;
    TextStatus assign(std::wstring_view text) noexcept;
    void erase(bool backward) noexcept;
    void move(bool backward, bool extend, bool word = false) noexcept;

    TextStatus begin_edit() noexcept;
    void finish_edit() noexcept;
    void cancel_edit() noexcept;

    private:
    Size boundary(Size position) const noexcept;
    Size adjacent(Size position, bool backward) const noexcept;
    TextStatus reject_edit(TextStatus status) noexcept;

    Size byte_limit_;
    std::wstring text_;
    Size caret_ = 0;
    Size anchor_ = 0;

    std::wstring checkpoint_;
    Size checkpoint_caret_ = 0;
    Size checkpoint_anchor_ = 0;

    bool editing_ = false;
    TextStatus edit_status_ = TextStatus::ready;
};

} // namespace SAVi::Unicode
