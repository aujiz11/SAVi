#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace SAVi {
    using I8 = std::int8_t;
    using I16 = std::int16_t;
    using I32 = std::int32_t;
    using I64 = std::int64_t;

    using U8 = std::uint8_t;
    using U16 = std::uint16_t;
    using U32 = std::uint32_t;
    using U64 = std::uint64_t;

    using Size = std::size_t;
    using PtrDiff = std::ptrdiff_t;
    using IPtr = std::intptr_t;
    using UPtr = std::uintptr_t;

    template <Size N>
    using ByteArray = std::array<U8, N>;

} // namespace SAVi
