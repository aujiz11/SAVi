/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"
#include "CVector.h"

SAMP_BEGIN_PACKED

class CLabel {
    public:
    IDirect3DDevice9* m_pDevice;
    ID3DXSprite* m_pSprite;

    CLabel(IDirect3DDevice9* pDevice);
    ~CLabel();

    void OnLostDevice();
    void OnResetDevice();
    BOOL HasNoObstacles(CVector position);
    void Begin();
    void End();
    void Draw(CVector* pPosition, const char* szText, D3DCOLOR color, BOOL bShadow, bool bNoObstacles);
};

CLabel*& RefLabel();

SAMP_END_PACKED
