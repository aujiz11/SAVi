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

#include "runtime.hpp"

#include "config.hpp"
#include "client/client.hpp"
#include "client/session.hpp"
#include "unicode/chat/feature.hpp"
#include "unicode/input/feature.hpp"
#include "unicode/labels.hpp"
#include "unicode/dialog/feature.hpp"
#include "logger.hpp"

#include <atomic>
#include <array>
#include <cstdio>
#include <memory>
#include <utility>

namespace SAVi {
namespace {

// Feature ownership and native session wiring

struct PluginRuntime {
    const Config::Options options;
    Client::Session session;
    Unicode::RenderContext rendering;
    UnicodeChat::Feature chat;
    UnicodeInput::Feature input;
    UnicodeLabels::Feature labels;
    UnicodeDialog::Feature dialog;

    explicit PluginRuntime(Config::Options configured)
        : options(std::move(configured)), session(options), chat(session, rendering, options.locale),
          input(session, session.input_binding, rendering, options.locale), labels(session, rendering, options.locale),
          dialog(session, rendering, options.locale) {
        session.chat = &chat;
        session.input = &input;
        session.labels = &labels;
        session.dialog = &dialog;
        session.rendering = &rendering;
    }
};

std::atomic_flag initialization_started = ATOMIC_FLAG_INIT;

// Bootstrap diagnostics

void log_feature(const char* name, const Client::FeatureReport& report) noexcept {
    const char* state = "disabled";

    switch (report.state) {
    case Client::FeatureState::active:
        state = "active";
        break;
    case Client::FeatureState::unsupported:
        state = "unsupported";
        break;
    case Client::FeatureState::failed:
        state = "failed";
        break;
    default:
        break;
    }

    char message[256]{};
    std::snprintf(message, sizeof(message), "Feature %s, %s.", state, report.reason);
    Logger::write(report.state == Client::FeatureState::failed ? Logger::Level::warning : Logger::Level::info, name, message);
}

const char* observation_name(SAVi::Client::ObservationState state) noexcept {
    switch (state) {
    case SAVi::Client::ObservationState::not_loaded:
        return "not loaded at callback";
    case SAVi::Client::ObservationState::dl_candidate:
        return "DL candidate, not verified";
    case SAVi::Client::ObservationState::unknown:
    default:
        return "unknown";
    }
}

void log_client_observation(const SAVi::Client::Observation& observed) noexcept {
    std::array<char, 512> diagnostic{};
    std::snprintf(
        diagnostic.data(),
        diagnostic.size(),
        "samp.dll: %s, timestamp=%08lx, image_size=%08lx, chat_bytes=%u, label_bytes=%u.",
        observation_name(observed.state),
        static_cast<unsigned long>(observed.timestamp),
        static_cast<unsigned long>(observed.image_size),
        static_cast<unsigned>(observed.chat_bytes_match),
        static_cast<unsigned>(observed.label_bytes_match));
    SAVi::Logger::write(SAVi::Logger::Level::info, "Client", diagnostic.data());
}

} // namespace

// Deferred initialization and publication

void initialize(HINSTANCE module) noexcept {
    if (initialization_started.test_and_set(std::memory_order_relaxed)) {
        return;
    }

    SAVi::Logger::initialize();
    SAVi::Logger::write(SAVi::Logger::Level::info, "Bootstrap", "InitializeASI started.");
    log_client_observation(SAVi::Client::observe_loaded_client());

    try {
        auto options = Config::read_options(module);
        Config::log_configuration(options);
        auto candidate = std::make_unique<PluginRuntime>(std::move(options));
        const bool unicode_is_active = Client::install(candidate->session);
        log_feature("UnicodeChat", candidate->session.report.chat);
        log_feature("UnicodeInput", candidate->session.report.input);
        log_feature("UnicodeLabels", candidate->session.report.labels);
        log_feature("UnicodeDialog", candidate->session.report.dialog);

        if (candidate->session.published) {
            candidate.release();
        }

        SAVi::Logger::write(
            SAVi::Logger::Level::info, "Bootstrap", unicode_is_active ? "Unicode plugin activated." : "Unicode plugin inactive, native paths retained.");
        SAVi::Logger::write(SAVi::Logger::Level::info, "Bootstrap", "Initialization finished.");
    } catch (...) {
        SAVi::Logger::write(SAVi::Logger::Level::error, "Bootstrap", "Initialization unavailable, original paths retained.");
    }
}

} // namespace SAVi
