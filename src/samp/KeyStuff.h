/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"

class CPad;

SAMP_BEGIN

namespace KeyStuff {
CPad& RefLocalPlayerKeys();
CPad* ArrayPlayerKeys();
CPad*& RefInternalKeys();
bool*& RefDriveByLeft();
bool*& RefDriveByRight();
bool& RefSavedDriveByLeft();
bool& RefSavedDriveByRight();

void Initialize();
void UpdateKeys();
void ApplyKeys();
void SetKeys(int nPlayer, const CPad* pKeys);
void ApplyKeys(int nPlayer);
CPad* GetInternalKeys();
CPad* GetKeys();
CPad* GetKeys(int nPlayer);
void ResetKeys(int nPlayer);
void ResetInternalKeys();
} // namespace KeyStuff

SAMP_END
