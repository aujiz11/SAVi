/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"
#include "CObjectPool.h"

/*
    commands:
        CreateObject(int model, float posx, float posy, float posz, float rotx, float, roty, float rotz);
        SetPlayerInterior(int id);
        RemoveBuildingForPlayer(int model, float posx, float posy, float, posz, float radius);
        SetPlayerCameraPos(float posx, float posy, float posz);
        AddStaticVehicle/CreateVehicle(int model, float posx, float posy, float posz, float rot, int clr1, int clr2);
        SetPlayerCameraLookAt() - dummy

    example:
        CreateObject(11933, 0, 0, 10, 0, 0, 0, 100)

    one line can contain only one command
*/

SAMP_BEGIN_PACKED

namespace DebugScript {
enum {
    LINE_BUFFER_LENGTH = 256
};

CObjectPool*& RefPrivateObjectPool();
unsigned short& RefObjectCount();
CVector& RefNewCameraPos();

void Initialize(const char* szFile); // delete old object pool before calling
void ProcessLine(const char* szLine);
char* GetCommandParams(char* szLine); // (...)
void CreateVehicle(const char* szParams);
void CreateObject(const char* szParams);
} // namespace DebugScript

SAMP_END_PACKED
