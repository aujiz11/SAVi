/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"

class CRunningScript;

SAMP_BEGIN

namespace Scripting {
struct OpcodeInfo {
    unsigned short m_wOpCode;
    char m_szParams[16]; // i - int, f - float, v - var, s - string, z - zero terminating
};

typedef int(__thiscall* ProcessOneCommandFn)(CRunningScript*);

CRunningScript*& RefThread();
unsigned char* ArrayBuffer(); // [256]
unsigned long& RefLastUsedOpcode();
unsigned long** ArrayThreadLocals(); // [18]
BOOL& RefLocalDebug();
ProcessOneCommandFn& RefProcessOneCommand();

void Initialize();
int ExecBuffer();
static int(__cdecl* FunctionProcessCommand())(const OpcodeInfo*, ...);
template <typename... Args>
int ProcessCommand(const OpcodeInfo* pOpcodeInfo, Args... args) {
    return FunctionProcessCommand()(pOpcodeInfo, args...);
}
} // namespace Scripting

SAMP_END
