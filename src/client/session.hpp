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

#include "client/client.hpp"
#include "client/input.hpp"
#include "config.hpp"

namespace SAVi::UnicodeChat {
class Feature;
}

namespace SAVi::UnicodeInput {
class Feature;
}

namespace SAVi::UnicodeLabels {
class Feature;
}

namespace SAVi::UnicodeDialog {
class Feature;
}

namespace SAVi::Unicode {
struct RenderContext;
}

namespace SAVi::Client {

// Runtime owns this state; callbacks borrow the published session and feature objects.
struct Session {
    explicit Session(const Config::Options& requested) noexcept : options(requested) {}

    const Config::Options& options;

    struct Capabilities {
        bool chat = false;
        bool input = false;
        bool labels = false;
        bool dialog = false;
    } features;

    InstallReport report;
    UPtr module_base = 0;
    UPtr extension_base = 0;
    std::atomic_bool hooks_are_active{false};
    bool published = false;
    bool long_messages = false;

    UnicodeChat::Feature* chat = nullptr;
    UnicodeInput::Feature* input = nullptr;
    UnicodeLabels::Feature* labels = nullptr;
    UnicodeDialog::Feature* dialog = nullptr;
    Unicode::RenderContext* rendering = nullptr;

    WindowBinding window_binding;
    InputBinding input_binding;
};

} // namespace SAVi::Client
