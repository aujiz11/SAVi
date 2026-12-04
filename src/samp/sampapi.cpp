/*
    This is a SAMP API project file.
    Developer: LUCHARE <luchare.dev@gmail.com>

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#include "sampapi.h"
#include <windows.h>

namespace SAMP {

std::uintptr_t GetBase() noexcept {
    static const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleA("samp.dll"));
    return base;
}

} // namespace SAMP
