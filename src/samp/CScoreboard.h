/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"
#include "CRect.h"

SAMP_BEGIN_PACKED

class CScoreboard {
    public:
    BOOL m_bIsEnabled;
    int m_nPlayerCount;
    float m_position[2];
    float m_fScalar;
    float m_size[2];
    float pad[5];
    IDirect3DDevice9* m_pDevice;
    CDXUTDialog* m_pDialog;
    CDXUTListBox* m_pListBox;
    int m_nCurrentOffset;
    BOOL m_bIsSorted;

    CScoreboard(IDirect3DDevice9* pDevice);

    void Recalc();
    void GetRect(CRect* pRect);
    void Close(bool bHideCursor);
    void ResetDialogControls(CDXUTDialog* pDialog);
    void SendNotification();
    void UpdateList();
    void Draw();
    void Enable();
};

CScoreboard*& RefScoreboard();

SAMP_END_PACKED
