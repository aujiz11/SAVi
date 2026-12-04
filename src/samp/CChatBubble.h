/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"

SAMP_BEGIN_PACKED

class CChatBubble {
    public:
    struct Player {
        BOOL m_bExists;
        char m_szText[256];
        int m_creationTick;
        int m_lifeSpan;
        D3DCOLOR m_color;
        float m_fDrawDistance;
        int m_nMaxLineLength;
    } m_player[1004];

    CChatBubble();

    void Add(ID nPlayer, const char* szText, D3DCOLOR color, float fDrawDistance, int lifeSpan);
    void Draw();
};

CChatBubble*& RefChatBubble();

SAMP_END_PACKED
