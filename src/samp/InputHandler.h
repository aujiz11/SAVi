/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"

SAMP_BEGIN

void SwitchWindowedMode();

namespace InputHandler {
enum {
    MAX_ANTICHEAT_DETECT_COUNT = 0xA
};

void*& RefPrevWindowProc();
unsigned int& RefAntiCheatDetectCount();

int WindowProc(unsigned int uMsg, unsigned int wParam, long lParam);
BOOL KeyPressHandler(unsigned int nKey);
BOOL CharInputHandler(unsigned int nChar);
BOOL Initialize();
} // namespace InputHandler

SAMP_END
