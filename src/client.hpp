#pragma once

#include <cstdint>
#include <string>

namespace SAVi::Client {

enum class ObservationState {
    not_loaded,
    unknown,
    dl_candidate
};

struct Observation {
    ObservationState state = ObservationState::not_loaded;
    std::uint32_t timestamp = 0;
    std::uint32_t image_size = 0;
    bool chat_bytes_match = false;
    bool label_bytes_match = false;
};

struct Options {
    bool enabled = true;
    bool labels = true;
    bool chat = true;
    std::wstring locale = L"en-us";
};

Observation observe_loaded_client() noexcept;

bool install(const Options& options) noexcept;

#ifdef SAVI_FIXTURE_BUILD
// Pure owned-history regression, with no client module or host calls.
bool verify_history_retention() noexcept;
// API-backed row and viewport checks on owned memory, with no host calls.
bool verify_chat_api_access() noexcept;
#endif

} // namespace SAVi::Client
