/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"
#include "CRect.h"

SAMP_BEGIN_PACKED

class CDialog {
    public:
    enum DialogType {
        DIALOG_MESSAGEBOX,
        DIALOG_INPUT,
        DIALOG_LIST,
        DIALOG_PASSWORD,
        DIALOG_TABLIST,
        DIALOG_HEADERSLIST
    };

    IDirect3DDevice9* m_pDevice;
    unsigned long m_position[2];
    unsigned long m_size[2];
    unsigned long m_buttonOffset[2];
    CDXUTDialog* m_pDialog;
    CDXUTListBox* m_pListbox;
    CDXUTIMEEditBox* m_pEditbox;
    BOOL m_bIsActive;
    int m_nType;
    int m_nId;
    char* m_szText;
    int m_textSize[2];
    char m_szCaption[65];
    BOOL m_bServerside;
    int m_nColumnCount;
    char m_szColumnTitles[4][129];
    int m_columnWidths[4];

    CDialog(IDirect3DDevice9* pDevice);

    void GetScreenRect(CRect* pRect);
    int GetTextScreenLength(const char* szString);
    void Hide();
    void ResetDialogControls(CDXUTDialog* pDialog);
    void Show(
        int nId,
        int nType,
        const char* szCaption,
        const char* szText,
        const char* szLeftButton,
        const char* szRightButton,
        BOOL bServerside);
    void Close(char nProcessButton);
    void Draw();
    void UpdateRects();
};

CDialog*& RefDialog();

SAMP_END_PACKED
