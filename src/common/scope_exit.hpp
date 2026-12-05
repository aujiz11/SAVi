#pragma once

#include <type_traits>
#include <utility>

namespace SAVi::Common {

template <typename F>
    requires(std::is_nothrow_invocable_v<F&> && std::is_nothrow_move_constructible_v<F>)
class [[nodiscard]] ScopeExit {
    public:
    explicit ScopeExit(F cleanup) noexcept : cleanup_(std::move(cleanup)) {}

    ScopeExit(const ScopeExit&) = delete;
    ScopeExit& operator=(const ScopeExit&) = delete;
    ScopeExit& operator=(ScopeExit&&) = delete;

    ScopeExit(ScopeExit&& other) noexcept : cleanup_(std::move(other.cleanup_)), active_(std::exchange(other.active_, false)) {}

    ~ScopeExit() noexcept {
        if (active_) {
            cleanup_();
        }
    }

    void release() noexcept {
        active_ = false;
    }

    private:
    F cleanup_;
    bool active_ = true;
};

template <typename F>
ScopeExit(F) -> ScopeExit<std::decay_t<F>>;

} // namespace SAVi::Common
