#include "runtime.hpp"

#include <windows.h>

#if !defined(_WIN32) || !defined(_MSC_VER) || !defined(_M_IX86) || defined(__clang__)
#error SAVi requires Windows and Microsoft cl.exe targeting x86.
#endif

static_assert(sizeof(void*) == 4, "SAVi requires 32-bit pointers.");
static_assert(_MSVC_LANG >= 202002L, "SAVi requires C++20 or later.");

namespace {
HINSTANCE plugin_module = nullptr;
}

extern "C" void __cdecl InitializeASI() noexcept {
    SAVi::initialize(plugin_module);
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        plugin_module = module;
    }
    return TRUE;
}
