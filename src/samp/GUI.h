/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"

class CDXUTControl;
class CDXUTDialogResourceManager;

SAMP_BEGIN_PACKED

namespace GUI {
CDXUTDialogResourceManager*& RefResourceMgr();

CDXUTDialog*& RefGameUi();
CDXUTDialog*& RefScoreboard();
CDXUTDialog*& RefDialog();
CDXUTDialog*& RefClassSelection();

IDirect3DSurface9*& RefCursor();
IDirect3DDevice9*& RefDevice();

void Initialize();

void OnLostDevice();
void OnResetDevice();

void GameUIEventHandler(unsigned int nEvent, int nControlId, CDXUTControl* pControl, void* pUserContext);
void ScoreboardEventHandler(unsigned int nEvent, int nControlId, CDXUTControl* pControl, void* pUserContext);
void DialogEventHandler(unsigned int nEvent, int nControlId, CDXUTControl* pControl, void* pUserContext);
void ClassSelectionEventHandler(unsigned int nEvent, int nControlId, CDXUTControl* pControl, void* pUserContext);
} // namespace GUI

SAMP_END_PACKED
