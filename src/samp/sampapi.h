/*
    This is a SAMP API project file.
    Developer: LUCHARE <luchare.dev@gmail.com>

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#if !defined(_WIN32) || !defined(_MSC_VER) || !defined(_M_IX86) || defined(__clang__)
#error The SAVi SAMP-API library requires Windows and Microsoft cl.exe targeting x86.
#endif

#include <cstdint>

#define SAMP_BEGIN namespace SAMP {
#define SAMP_END }
#define SAMP_BEGIN_PACKED __pragma(pack(push, 1)) SAMP_BEGIN
#define SAMP_END_PACKED SAMP_END __pragma(pack(pop))

struct ID3DXFont;
struct ID3DXSprite;
struct ID3DXRenderToSurface;
struct ID3DXLine;

struct IDirect3DSurface9;
struct IDirect3DTexture9;
struct IDirect3DDevice9;
struct IDirect3DStateBlock9;

class CDXUTDialog;
class CDXUTListBox;
class CDXUTEditBox;
class CDXUTScrollBar;
class CDXUTIMEEditBox;

namespace SAMP {

using D3DCOLOR = unsigned long;
using TICK = unsigned long;
using BOOL = int;
using GTAREF = int; // gta pool reference (scm handle)
using ID = unsigned short; // player, vehicle, object, etc
using NUMBER = unsigned char;
using CMDPROC = void(__cdecl*)(const char*);

// Call only after the client adapter verifies the loaded DL-R1 module.
std::uintptr_t GetBase() noexcept;

inline std::uintptr_t GetAddress(std::uintptr_t offset) noexcept {
    return GetBase() + offset;
}

} // namespace SAMP
