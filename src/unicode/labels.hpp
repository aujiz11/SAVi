/*
 * SAVi - An ASI add-on for San Andreas Multiplayer
 * https://github.com/aujiz11/SAVi
 *
 * Copyright (c) 2026 Le Tuan Kiet (Aujiz)
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * You may redistribute and modify this file under the terms of the
 * GNU General Public License, version 2. See LICENSE for the full terms.
*/

#pragma once

#include "client/drawing.hpp"
#include "unicode/renderer.hpp"

namespace SAVi::UnicodeLabels {

// Projected label preparation and drawing

class Feature {
    public:
    Feature(Client::Session& session, Unicode::RenderContext& rendering, const std::wstring& locale) noexcept
        : session_(session), rendering_(rendering), locale_(locale) {}
    Feature(const Feature&) = delete;
    Feature& operator=(const Feature&) = delete;

    bool draw(const Client::LabelDraw& request) noexcept;

    private:
    bool try_draw(const Client::LabelDraw& request);

    Client::Session& session_;
    Unicode::RenderContext& rendering_;
    const std::wstring& locale_;

    struct Diagnostics {
        Logger::OnceNotice label_input, invalid_label, label_submit, label_draw, label_exception;
    } diagnostics_;
};

} // namespace SAVi::UnicodeLabels
