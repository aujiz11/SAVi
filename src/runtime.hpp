#pragma once
#include <windows.h>

namespace SAVi {
    // Deferred initialization, never called from DllMain
    // Active state has process lifetime
    void initialize(HINSTANCE module) noexcept;
} // namespace SAVi
