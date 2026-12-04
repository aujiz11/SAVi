/*
    This is a SAMP API project file.
    Developer: LUCHARE <luchare.dev@gmail.com>

    See more here https://github.com/LUCHARE/SAMP-API

    Copyright (c) 2018 BlastHack Team <BlastHack.Net>. All rights reserved.
*/

#pragma once

#include "sampapi.h"

namespace SAMP {

class CPoint {
    public:
    long x, y;

    CPoint();
    CPoint(long x, long y);
};

} // namespace SAMP
