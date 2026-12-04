/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"

SAMP_BEGIN

namespace Commands {
void Default(const char*);
void TestDeathWindow(const char*);
void ToggleCameraTargetLabels(const char*);
void SetChatPageSize(const char*);
void SetChatFontSize(const char*);
void DrawNameTagStatus(const char*);
void DrawChatTimestamps(const char*);
void ToggleAudioStreamMessages(const char*);
void ToggleURLMessages(const char*);
void PrintMemory(const char*);
void SetFrameLimiter(const char*);
void ToggleHeadMoves(const char*);
void Quit(const char*);
void CmpStat(const char*); //dummy
void SavePosition(const char*);
void SavePositionOnly(const char*);
void PrintCurrentInterior(const char*);
void ToggleObjectsLight(const char*);
void ToggleDebugLabels(const char*);
void SendRconCommand(const char*);

namespace Debug {
void SetPlayerSkin(const char*);
void CreateVehicle(const char*);
void EnableVehicleSelection(const char*);
void SetWorldWeather(const char*);
void SetWorldTime(const char*);
} // namespace Debug

void Setup();
} // namespace Commands

SAMP_END
