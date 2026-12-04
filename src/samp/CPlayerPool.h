/*
    This is a SAMP (0.3.DL-1) API project file.
    Developers: LUCHARE <luchare.dev@gmail.com>, ARMOR

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"
#include "CPlayerInfo.h"
#include "CLocalPlayer.h"
#include <string>

class CObject;

SAMP_BEGIN_PACKED

class CPlayerPool {
    public:
    enum {
        MAX_PLAYERS = 1004
    };

    ID m_nLocalPlayerId;
#ifndef _DEBUG
    private:
    int __align;

    public:
#endif
    std::string m_szLocalPlayerName;
    CLocalPlayer* pLocalPlayer;
    int m_nLargestId;
    CPlayerInfo* m_pObject[MAX_PLAYERS];
    BOOL m_bNotEmpty[MAX_PLAYERS];
    BOOL m_bPrevCollisionFlag[MAX_PLAYERS];
    int m_nLocalPlayerPing;
    int m_nLocalPlayerScore;
    CPlayerPool();
    ~CPlayerPool();

    void UpdateLargestId();
    void Process();
    ID Find(::CPed* pGamePed);
    void Deactivate();
    void ForceCollision();
    void RestoreCollision();
    BOOL Delete(ID nId, int nReason = 0);
    BOOL Create(ID nId, const char* szName, BOOL bIsNPC);
    CRemotePlayer* GetPlayer(ID nId);
    const char* GetLocalPlayerName();
    BOOL IsDisconnected(ID nId);
    BOOL IsConnected(ID nId);
    void SetLocalPlayerName(const char* szName);
    void SetAt(ID nId, CPlayerInfo* pObject);
    int GetScore(ID nId);
    int GetPing(ID nId);
    const char* GetName(ID nId);
    int GetLocalPlayerPing();
    int GetLocalPlayerScore();
    int GetCount(BOOL bIncludeNPC = 0);
    CLocalPlayer* GetLocalPlayer();
    CObject* FindAccessory(::CObject* pGameObject);
};

SAMP_END_PACKED
