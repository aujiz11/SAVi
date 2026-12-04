/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"

SAMP_BEGIN_PACKED

class CNetStats {
    public:
    unsigned long m_dwLastTotalBytesSent;
    unsigned long m_dwLastTotalBytesRecv;
    unsigned long m_dwLastUpdateTick;
    unsigned long m_dwBPSUpload;
    unsigned long m_dwBPSDownload;
    IDirect3DDevice9* m_pDevice;

    CNetStats(IDirect3DDevice9* pDevice);

    void Draw();
};

CNetStats*& RefNetStats();

SAMP_END_PACKED
