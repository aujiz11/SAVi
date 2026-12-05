#pragma once

#include <cstddef>
#include <cstdint>
#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace SAVi::Unicode {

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
    std::uint32_t start = 0;
    std::uint32_t length = 0;
    std::uint32_t argb = 0;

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

inline constexpr std::size_t max_input_bytes = 64 * 1024;

TextResult decode_text(std::string_view bytes, std::uint32_t default_argb, std::size_t verified_limit) noexcept;
Utf8Result encode_text(std::wstring_view text, std::size_t byte_limit) noexcept;

} // namespace SAVi::Unicode
