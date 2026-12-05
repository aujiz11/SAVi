#pragma once
#include <windows.h>
#include <string>

namespace SAVi::Config {
    struct Options {
        bool enabled = true;
        bool labels = true;
        bool chat = true;
        bool input = true;
        std::wstring locale = L"en-us";
    };

    Options read_options(HINSTANCE module);
    void log_configuration(const Options& options) noexcept;
} // namespace SAVi::Config
