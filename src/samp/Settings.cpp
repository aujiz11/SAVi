/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#include "Settings.h"

SAMP_BEGIN

Settings& RefSettings() {
    return *(Settings*)GetAddress(0x2ABE78);
}

void Settings::Initialize() {
    ((void(__cdecl*)())GetAddress(0xC5C90))();
}

void Settings::GetFromCommandLine(const char* szLine, char* szBuffer) {
    ((void(__cdecl*)(const char*, char*))GetAddress(0xC5590))(szLine, szBuffer);
}

void Settings::GetFromQuotes(const char* szLine, char* szBuffer) {
    ((void(__cdecl*)(const char*, char*))GetAddress(0xC55E0))(szLine, szBuffer);
}

SAMP_END
