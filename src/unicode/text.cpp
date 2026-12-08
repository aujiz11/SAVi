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

#include "unicode/text.hpp"

#include "common/types.hpp"
#include "logger.hpp"

#include <windows.h>

#include <array>
#include <algorithm>
#include <cwctype>

namespace SAVi::Unicode {
namespace {

constexpr Size color_digit_count = 6;
constexpr Size color_tag_length = color_digit_count + 2;

TextResult reject_text(TextStatus status, DWORD error_code = ERROR_SUCCESS) noexcept {
    static std::array<Logger::OnceNotice, static_cast<Size>(TextStatus::unavailable) + 1> rejection_notices;
    const char* reason = nullptr;

    switch (status) {
    case TextStatus::invalid_bytes:
        reason = "MultiByteToWideChar rejected the UTF-8 byte sequence";
        break;
    case TextStatus::embedded_nul:
        reason = "Embedded NUL in bounded input, decoding rejected";
        break;
    case TextStatus::too_long:
        reason = "Input exceeds its verified byte limit, decoding rejected";
        break;
    case TextStatus::invalid_utf16:
        reason = "Invalid UTF-16 input, encoding rejected";
        break;
    case TextStatus::invalid_control:
        reason = "Control character in single-line input, edit rejected";
        break;
    case TextStatus::unavailable:
        reason = "Exception during decoding or color-span allocation";
        break;
    case TextStatus::ready:
        return {status, {}};
    }

    auto& notice = rejection_notices[static_cast<Size>(status)];

    if (error_code != ERROR_SUCCESS) {
        notice.write_code(Logger::Level::warning, "Text", reason, error_code);
    } else {
        notice.write(Logger::Level::warning, "Text", reason);
    }

    return {status, {}};
}

int hex_digit_value(wchar_t value) noexcept {
    if (value >= L'0' && value <= L'9') {
        return value - L'0';
    }

    if (value >= L'A' && value <= L'F') {
        return value - L'A' + 10;
    }

    if (value >= L'a' && value <= L'f') {
        return value - L'a' + 10;
    }

    return -1;
}

bool parse_color_tag(std::wstring_view input, U32& rgb) noexcept {
    if (input.size() < color_tag_length) {
        return false;
    }

    if (input.front() != L'{' || input[color_tag_length - 1] != L'}') {
        return false;
    }

    U32 parsed_rgb = 0;

    for (Size digit_index = 1; digit_index <= color_digit_count; ++digit_index) {
        const int digit = hex_digit_value(input[digit_index]);

        if (digit < 0) {
            return false;
        }

        parsed_rgb = (parsed_rgb << 4) | static_cast<U32>(digit);
    }

    rgb = parsed_rgb;
    return true;
}

StyledText parse_color_spans(std::wstring_view decoded, U32 default_argb) {
    StyledText styled_text;
    styled_text.text.reserve(decoded.size());
    const auto default_alpha = default_argb & 0xff000000u;
    auto active_argb = default_argb;

    for (Size input_position = 0; input_position < decoded.size();) {
        U32 tag_rgb = 0;

        if (parse_color_tag(decoded.substr(input_position), tag_rgb)) {
            active_argb = default_alpha | tag_rgb;
            input_position += color_tag_length;
            continue;
        }

        // Malformed tags remain literal, span offsets count UTF-16 code units
        const auto output_position = static_cast<U32>(styled_text.text.size());

        if (styled_text.colors.empty() || styled_text.colors.back().argb != active_argb) {
            styled_text.colors.push_back({output_position, 0, active_argb});
        }

        const wchar_t code_unit = decoded[input_position];
        ++styled_text.colors.back().length;
        styled_text.has_non_ascii |= code_unit > 0x7f;
        styled_text.text.push_back(code_unit);
        ++input_position;
    }

    return styled_text;
}

} // namespace

// Bounded UTF-8 and UTF-16 conversion

TextResult decode_text(std::string_view bytes, U32 default_argb, Size verified_limit) noexcept {
    if (bytes.size() > verified_limit || bytes.size() > max_input_bytes) {
        return reject_text(TextStatus::too_long);
    }

    if (bytes.find('\0') != std::string_view::npos) {
        return reject_text(TextStatus::embedded_nul);
    }

    if (bytes.empty()) {
        return {TextStatus::ready, {}};
    }

    try {
        const auto input_byte_count = static_cast<int>(bytes.size());
        const int required_code_units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), input_byte_count, nullptr, 0);

        if (required_code_units == 0) {
            return reject_text(TextStatus::invalid_bytes, GetLastError());
        }

        std::wstring decoded(static_cast<Size>(required_code_units), L'\0');
        const int converted_code_units =
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), input_byte_count, decoded.data(), required_code_units);

        if (converted_code_units != required_code_units) {
            const DWORD error_code = converted_code_units == 0 ? GetLastError() : ERROR_SUCCESS;
            return reject_text(TextStatus::invalid_bytes, error_code);
        }

        return {TextStatus::ready, parse_color_spans(decoded, default_argb)};
    } catch (...) {
        return reject_text(TextStatus::unavailable);
    }
}

Utf8Result encode_text(std::wstring_view text, Size byte_limit) noexcept {
    if (text.size() > max_input_bytes) {
        return {TextStatus::too_long, {}};
    }

    if (text.find(L'\0') != std::wstring_view::npos) {
        return {TextStatus::embedded_nul, {}};
    }

    if (text.empty()) {
        return {TextStatus::ready, {}};
    }

    try {
        const int length = static_cast<int>(text.size());
        const int required = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, nullptr, 0, nullptr, nullptr);

        if (!required) {
            return {TextStatus::invalid_utf16, {}};
        }

        if (static_cast<Size>(required) > byte_limit || static_cast<Size>(required) > max_input_bytes) {
            return {TextStatus::too_long, {}};
        }

        std::string bytes(static_cast<Size>(required), '\0');

        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, bytes.data(), required, nullptr, nullptr) != required) {
            return {TextStatus::invalid_utf16, {}};
        }

        return {TextStatus::ready, std::move(bytes)};
    } catch (...) {
        return {TextStatus::unavailable, {}};
    }
}

// Edit selection and replacement

void EditBuffer::select(Size caret, Size anchor) noexcept {
    caret_ = boundary(caret);
    anchor_ = boundary(anchor);
}

TextStatus EditBuffer::replace(std::wstring_view insertion) noexcept {
    if (editing_ && edit_status_ != TextStatus::ready) {
        return edit_status_;
    }

    if (std::any_of(insertion.begin(), insertion.end(), [](wchar_t value) {
            return value < 0x20 || value == 0x7f;
        })) {
        return reject_edit(insertion.find(L'\0') == std::wstring_view::npos ? TextStatus::invalid_control : TextStatus::embedded_nul);
    }

    if (insertion.size() > byte_limit_) {
        return reject_edit(TextStatus::too_long);
    }

    try {
        const auto first = std::min(caret_, anchor_);
        const auto last = std::max(caret_, anchor_);
        std::wstring candidate = text_;
        candidate.replace(first, last - first, insertion);
        const auto encoded = encode_text(candidate, byte_limit_);

        if (encoded.status != TextStatus::ready) {
            return reject_edit(encoded.status);
        }

        text_.swap(candidate);
        caret_ = anchor_ = first + insertion.size();
        return TextStatus::ready;
    } catch (...) {
        return reject_edit(TextStatus::unavailable);
    }
}

TextStatus EditBuffer::assign(std::wstring_view text) noexcept {
    if (editing_ && edit_status_ != TextStatus::ready) {
        return edit_status_;
    }

    const auto old_caret = caret_;
    const auto old_anchor = anchor_;
    caret_ = text_.size();
    anchor_ = 0;
    const auto status = replace(text);

    if (status != TextStatus::ready && (!editing_ || edit_status_ == TextStatus::ready)) {
        caret_ = old_caret;
        anchor_ = old_anchor;
    }

    return status;
}

// Deletion and caret movement

void EditBuffer::erase(bool backward) noexcept {
    if (editing_ && edit_status_ != TextStatus::ready) {
        return;
    }

    const auto old_anchor = anchor_;

    if (caret_ == anchor_) {
        anchor_ = adjacent(caret_, backward);
    }

    if (replace({}) != TextStatus::ready && (!editing_ || edit_status_ == TextStatus::ready)) {
        anchor_ = old_anchor;
    }
}

void EditBuffer::move(bool backward, bool extend, bool word) noexcept {
    if (!extend && caret_ != anchor_ && !word) {
        caret_ = backward ? std::min(caret_, anchor_) : std::max(caret_, anchor_);
    } else {
        auto position = adjacent(caret_, backward);

        if (word) {
            while (position && position < text_.size() && !std::iswspace(text_[backward ? position - 1 : position])) {
                position = adjacent(position, backward);
            }
        }

        caret_ = position;
    }

    if (!extend) {
        anchor_ = caret_;
    }
}

// Atomic edit checkpoints

TextStatus EditBuffer::begin_edit() noexcept {
    if (editing_) {
        return edit_status_;
    }

    try {
        checkpoint_ = text_;
        checkpoint_caret_ = caret_;
        checkpoint_anchor_ = anchor_;
        editing_ = true;
        edit_status_ = TextStatus::ready;
        return TextStatus::ready;
    } catch (...) {
        editing_ = true;
        edit_status_ = TextStatus::unavailable;
        return TextStatus::unavailable;
    }
}

void EditBuffer::finish_edit() noexcept {
    editing_ = false;
    edit_status_ = TextStatus::ready;
    checkpoint_.clear();
}

void EditBuffer::cancel_edit() noexcept {
    reject_edit(TextStatus::unavailable);
    finish_edit();
}

// UTF-16 boundaries and edit rejection

Size EditBuffer::boundary(Size position) const noexcept {
    position = std::min(position, text_.size());

    if (position && position < text_.size() && text_[position] >= 0xdc00 && text_[position] <= 0xdfff) {
        --position;
    }

    return position;
}

Size EditBuffer::adjacent(Size position, bool backward) const noexcept {
    if (backward) {
        return position ? boundary(position - 1) : 0;
    }

    if (position >= text_.size()) {
        return text_.size();
    }

    const auto next = position + 1;

    return next < text_.size() && text_[next] >= 0xdc00 && text_[next] <= 0xdfff ? next + 1 : next;
}

TextStatus EditBuffer::reject_edit(TextStatus status) noexcept {
    if (editing_ && edit_status_ == TextStatus::ready) {
        text_.swap(checkpoint_);
        caret_ = checkpoint_caret_;
        anchor_ = checkpoint_anchor_;
        edit_status_ = status;
    }

    return status;
}

} // namespace SAVi::Unicode
