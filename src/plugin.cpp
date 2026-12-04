#include "client.hpp"
#include "logger.hpp"

#include <windows.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <cwchar>
#include <string>

#if !defined(_WIN32) || !defined(_MSC_VER) || !defined(_M_IX86) || defined(__clang__)
#error SAVi requires Windows and Microsoft cl.exe targeting x86.
#endif

static_assert(sizeof(void*) == 4, "SAVi requires 32-bit pointers.");
static_assert(_MSVC_LANG >= 202002L, "SAVi requires C++20 or later.");

namespace {
// Deferred bootstrap state.

std::atomic_flag initialization_started = ATOMIC_FLAG_INIT;
HINSTANCE plugin_module = nullptr;

const char* observation_name(SAVi::Client::ObservationState state) noexcept {
    switch (state) {
    case SAVi::Client::ObservationState::not_loaded:
        return "not loaded at callback";
    case SAVi::Client::ObservationState::dl_candidate:
        return "DL candidate, not verified";
    case SAVi::Client::ObservationState::unknown:
    default:
        return "unknown";
    }
}

void log_client_observation(const SAVi::Client::Observation& observed) noexcept {
    std::array<char, 512> diagnostic{};
    std::snprintf(
        diagnostic.data(),
        diagnostic.size(),
        "samp.dll: %s, timestamp=%08lx, image_size=%08lx, chat_bytes=%u, label_bytes=%u.",
        observation_name(observed.state),
        static_cast<unsigned long>(observed.timestamp),
        static_cast<unsigned long>(observed.image_size),
        static_cast<unsigned>(observed.chat_bytes_match),
        static_cast<unsigned>(observed.label_bytes_match));
    SAVi::Logger::write(SAVi::Logger::Level::info, "Client", diagnostic.data());
}

void log_configuration(const SAVi::Client::Options& options) noexcept {
    std::array<char, 512> diagnostic{};
    std::snprintf(
        diagnostic.data(),
        diagnostic.size(),
        "Unicode enabled=%u, chat=%u, labels=%u, input=UTF-8.",
        static_cast<unsigned>(options.enabled),
        static_cast<unsigned>(options.chat),
        static_cast<unsigned>(options.labels));
    SAVi::Logger::write(SAVi::Logger::Level::info, "Config", diagnostic.data());
}

bool resolve_settings_path(std::array<wchar_t, MAX_PATH>& settings_path) noexcept {
    const DWORD path_length = GetModuleFileNameW(plugin_module, settings_path.data(), static_cast<DWORD>(settings_path.size()));
    if (path_length == 0) {
        const DWORD error_code = GetLastError();
        SAVi::Logger::write_code(SAVi::Logger::Level::error, "Config", "GetModuleFileNameW, settings path unavailable", error_code);
        return false;
    }
    if (path_length < 4 || path_length >= settings_path.size() || settings_path[path_length - 4] != L'.') {
        SAVi::Logger::write(SAVi::Logger::Level::error, "Config", "ASI path is truncated or has no replaceable extension, Unicode disabled.");
        return false;
    }

    std::wmemcpy(settings_path.data() + path_length - 3, L"ini", 3);
    return true;
}

SAVi::Client::Options read_options() {
    SAVi::Client::Options options;
    std::array<wchar_t, MAX_PATH> settings_path{};
    if (!resolve_settings_path(settings_path)) {
        options.enabled = false;
        return options;
    }

    options.enabled = GetPrivateProfileIntW(L"Unicode", L"Enabled", 1, settings_path.data()) != 0;
    options.labels = GetPrivateProfileIntW(L"Unicode", L"Labels", 1, settings_path.data()) != 0;
    options.chat = GetPrivateProfileIntW(L"Unicode", L"Chat", 1, settings_path.data()) != 0;

    std::array<wchar_t, 64> locale_name{};
    GetPrivateProfileStringW(L"Unicode", L"Locale", L"en-us", locale_name.data(), static_cast<DWORD>(locale_name.size()), settings_path.data());
    if (!IsValidLocaleName(locale_name.data())) {
        options.enabled = false;
        SAVi::Logger::write(SAVi::Logger::Level::error, "Config", "Invalid Locale configuration, Unicode disabled.");
        return options;
    }

    options.locale = locale_name.data();
    return options;
}
} // namespace

extern "C" void __cdecl InitializeASI() noexcept {
    if (initialization_started.test_and_set(std::memory_order_relaxed)) {
        return;
    }

    SAVi::Logger::initialize();
    SAVi::Logger::write(SAVi::Logger::Level::info, "Bootstrap", "InitializeASI started.");
    log_client_observation(SAVi::Client::observe_loaded_client());

    try {
        const auto options = read_options();
        log_configuration(options);
        const bool unicode_is_active = SAVi::Client::install(options);
        SAVi::Logger::write(
            SAVi::Logger::Level::info, "Bootstrap", unicode_is_active ? "Unicode addon activated." : "Unicode addon inactive, native paths retained.");
        SAVi::Logger::write(SAVi::Logger::Level::info, "Bootstrap", "Initialization finished.");
    } catch (...) {
        SAVi::Logger::write(SAVi::Logger::Level::error, "Bootstrap", "Initialization unavailable, original paths retained.");
    }
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        plugin_module = module;
    }
    return TRUE;
}
