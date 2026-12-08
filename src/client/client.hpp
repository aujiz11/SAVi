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

#include "common/types.hpp"
#include <windows.h>

namespace SAVi::Client {

struct Session;

// Client status and installation
enum class ObservationState {
    not_loaded,
    unknown,
    dl_candidate
};

struct Observation {
    ObservationState state = ObservationState::not_loaded;
    U32 timestamp = 0;
    U32 image_size = 0;
    bool chat_bytes_match = false;
    bool label_bytes_match = false;
};

enum class FeatureState {
    disabled,
    unsupported,
    active,
    failed
};

struct FeatureReport {
    FeatureState state = FeatureState::disabled;
    const char* reason = "disabled by configuration";
};

struct InstallReport {
    FeatureReport chat, input, labels, dialog;
};

Observation observe_loaded_client() noexcept;

bool install(Session& session) noexcept;

} // namespace SAVi::Client
