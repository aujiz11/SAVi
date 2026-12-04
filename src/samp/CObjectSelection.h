/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"

SAMP_BEGIN_PACKED

class CObjectSelection {
    public:
    BOOL m_bIsActive;
    ID m_nHoveredObject;

    CObjectSelection();

    ID DefineObject();
    void DrawLabels();
    void Enable(BOOL bEnable);
    void Draw();
    void SendNotification();
    BOOL MsgProc(int uMsg, int wParam, int lParam);
};

CObjectSelection*& RefObjectSelection();

SAMP_END_PACKED
