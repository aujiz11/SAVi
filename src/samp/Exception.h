/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"

SAMP_BEGIN_PACKED

namespace Exception {
enum {
    MAX_EXCEPTIONS = 9
};

int& RefCount();
void*& RefContextRecord(); // PCONTEXT
char* ArrayCrashDialogText(); // [16384]

BOOL Print(int nCode, void* pExceptionPointers, const char* szWarning);
void SendCrashReport();
BOOL CrashDialogProc(void* hWnd, unsigned int uMsg, unsigned int wParam, long lParam);
void ConstructCrashDialogText(BOOL bModules);
long Handler(void* pExceptionPointers);
} // namespace Exception

SAMP_END_PACKED
