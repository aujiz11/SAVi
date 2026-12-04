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

class CAudioStream {
    public:
    enum {
        AUDIOSTREAM_MAX_STRING = 256
    };

    bool m_bInitialized;

    static int& RefStream();
    static bool& RefIsPlaying();
    static CVector& RefPosition();
    static bool& RefIs3d();
    static char* ArrayIcyUrl();
    static char* ArrayInfo();
    static char* ArrayUrl();
    static bool& RefNeedsToDestroy();
    static float& RefRadius();
    static char* ArrayIcyName();

    static void ConstructInfo();
    static void SyncProc(int handle, int channel, int data, void* user);
    static void Process(void* arglist);

    BOOL Reset();
    BOOL Stop(bool bWait);
    BOOL Play(const char* szUrl, CVector position, float fRadius, bool bIs3d);
    void ControlGameRadio();
    void DrawInfo();
};

CAudioStream*& RefAudioStream();

SAMP_END_PACKED
