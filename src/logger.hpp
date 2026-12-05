#pragma once

#include "common/types.hpp"

#include <atomic>

namespace SAVi::Logger {

enum class Level {
    info,
    warning,
    error
};

bool initialize() noexcept;
void write(Level level, const char* component, const char* message) noexcept;
void write_code(Level level, const char* component, const char* message, U32 code) noexcept;

class OnceNotice {
    public:
    void write(Level level, const char* component, const char* message) noexcept;
    void write_code(Level level, const char* component, const char* message, U32 code) noexcept;

    private:
    std::atomic_flag reported_ = ATOMIC_FLAG_INIT;
};

} // namespace SAVi::Logger
