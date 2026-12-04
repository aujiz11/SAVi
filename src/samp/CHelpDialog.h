/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"

SAMP_BEGIN_PACKED

class CHelpDialog {
    public:
    IDirect3DDevice9* m_pDevice;

    CHelpDialog(IDirect3DDevice9* pDevice = nullptr);

    void Show();
};

CHelpDialog*& RefHelpDialog();

SAMP_END_PACKED
