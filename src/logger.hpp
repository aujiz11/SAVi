#pragma once

#include <atomic>
#include <cstdint>

namespace SAVi::Logger {

enum class Level {
    info,
    warning,
    error
};

bool initialize() noexcept;
void write(Level level, const char* component, const char* message) noexcept;
void write_code(Level level, const char* component, const char* message, std::uint32_t code) noexcept;

class OnceNotice {
    public:
        void write(Level level, const char* component, const char* message) noexcept;
        void write_code(Level level, const char* component, const char* message, std::uint32_t code) noexcept;

    private:
        std::atomic_flag reported_ = ATOMIC_FLAG_INIT;
};

} // namespace SAVi::Logger
