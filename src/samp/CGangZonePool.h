/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"

SAMP_BEGIN_PACKED

struct GangZone {
    struct {
        float left;
        float bottom;
        float right;
        float top;
    } m_rect;
    D3DCOLOR m_color;
    D3DCOLOR m_altColor;
};

class CGangZonePool {
    public:
    enum {
        MAX_GANGZONES = 1024
    };

    GangZone* m_pObject[MAX_GANGZONES];
    BOOL m_bNotEmpty[MAX_GANGZONES];

    CGangZonePool();
    ~CGangZonePool();

    void Create(ID nId, float left, float top, float right, float bottom, D3DCOLOR color);
    void StartFlashing(ID nId, D3DCOLOR color);
    void StopFlashing(ID nId);
    void Delete(ID nId);
    void Draw();
};

SAMP_END_PACKED
