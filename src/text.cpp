#include "text.hpp"
#include "logger.hpp"

#include <windows.h>

#include <array>
#include <algorithm>
#include <cwctype>

namespace SAVi::Unicode {
namespace {

constexpr std::size_t color_digit_count = 6;
constexpr std::size_t color_tag_length = color_digit_count + 2;

TextResult reject_text(TextStatus status, DWORD error_code = ERROR_SUCCESS) noexcept {
    static std::array<Logger::OnceNotice, static_cast<std::size_t>(TextStatus::unavailable) + 1> rejection_notices;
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

    auto& notice = rejection_notices[static_cast<std::size_t>(status)];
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

bool parse_color_tag(std::wstring_view input, std::uint32_t& rgb) noexcept {
    if (input.size() < color_tag_length) {
        return false;
    }
    if (input.front() != L'{' || input[color_tag_length - 1] != L'}') {
        return false;
    }

    std::uint32_t parsed_rgb = 0;
    for (std::size_t digit_index = 1; digit_index <= color_digit_count; ++digit_index) {
        const int digit = hex_digit_value(input[digit_index]);
        if (digit < 0) {
            return false;
        }
        parsed_rgb = (parsed_rgb << 4) | static_cast<std::uint32_t>(digit);
    }

    rgb = parsed_rgb;
    return true;
}

StyledText parse_color_spans(std::wstring_view decoded, std::uint32_t default_argb) {
    StyledText styled_text;
    styled_text.text.reserve(decoded.size());
    const auto default_alpha = default_argb & 0xff000000u;
    auto active_argb = default_argb;

    for (std::size_t input_position = 0; input_position < decoded.size();) {
        std::uint32_t tag_rgb = 0;
        if (parse_color_tag(decoded.substr(input_position), tag_rgb)) {
            active_argb = default_alpha | tag_rgb;
            input_position += color_tag_length;
            continue;
        }

        // Malformed tags remain literal, span offsets count UTF-16 code units
        const auto output_position = static_cast<std::uint32_t>(styled_text.text.size());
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

TextResult decode_text(std::string_view bytes, std::uint32_t default_argb, std::size_t verified_limit) noexcept {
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

        std::wstring decoded(static_cast<std::size_t>(required_code_units), L'\0');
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

Utf8Result encode_text(std::wstring_view text, std::size_t byte_limit) noexcept {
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
        if (static_cast<std::size_t>(required) > byte_limit || static_cast<std::size_t>(required) > max_input_bytes) {
            return {TextStatus::too_long, {}};
        }
        std::string bytes(static_cast<std::size_t>(required), '\0');
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), length, bytes.data(), required, nullptr, nullptr) != required) {
            return {TextStatus::invalid_utf16, {}};
        }
        return {TextStatus::ready, std::move(bytes)};
    } catch (...) {
        return {TextStatus::unavailable, {}};
    }
}

} // namespace SAVi::Unicode
