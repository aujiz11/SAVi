/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"

SAMP_BEGIN_PACKED

class CObjectMaterialText {
    public:
    IDirect3DDevice9* m_pDevice;
    ID3DXSprite* m_pSprite;
    ID3DXSprite* m_pSprite_0; // maybe unused

    CObjectMaterialText(IDirect3DDevice9* pDevice);
    ~CObjectMaterialText();

    void OnResetDevice();
    void OnLostDevice();
    IDirect3DTexture9* Create(
        const char* szText,
        const char* szFont,
        char nFontSize,
        int nBgSizeX,
        int nBgSizeY,
        D3DCOLOR fontColor,
        D3DCOLOR bgColor,
        bool bBold,
        char align);
};

CObjectMaterialText*& RefObjectMaterialTextManager();

SAMP_END_PACKED
