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

#include "client/client.hpp"

#include "client/internal.hpp"
#include "client/profiles.hpp"
#include "common/scope_exit.hpp"

#include "samp/sampapi.h"
#include <bcrypt.h>
#include <MinHook.h>
#include <intrin.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <limits>
#include <type_traits>

namespace SAVi::Client {

using namespace Profiles;
using namespace Profiles::DlR1;
using namespace Profiles::Gta;
using namespace Profiles::Audio;
using namespace Profiles::Extension136;

static bool common_sites_match(HMODULE module) noexcept;
static bool label_sites_match(HMODULE module) noexcept;
static bool chat_sites_match(HMODULE module) noexcept;

Session* active_session = nullptr;
HMODULE pinned_audio_module = nullptr;
HMODULE pinned_extension_module = nullptr;

static bool read_image_headers(HMODULE module, IMAGE_NT_HEADERS32& nt) noexcept {
    IMAGE_DOS_HEADER dos{};

    if (!read_native_field(module, 0, dos)) {
        return false;
    }

    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < static_cast<LONG>(sizeof(dos)) || dos.e_lfanew > 0x100000) {
        return false;
    }

    if (!read_native_field(module, static_cast<UPtr>(dos.e_lfanew), nt)) {
        return false;
    }

    if (nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt.FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER32) || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        return false;
    }

    return true;
}

static Observation observe_client_image(HMODULE module) noexcept {
    Observation result{ObservationState::unknown};
    IMAGE_NT_HEADERS32 nt{};

    if (!read_image_headers(module, nt)) {
        return result;
    }

    result.timestamp = nt.FileHeader.TimeDateStamp;
    result.image_size = nt.OptionalHeader.SizeOfImage;

    if (result.timestamp != dl_timestamp || result.image_size != dl_image_size || nt.OptionalHeader.AddressOfEntryPoint != dl_entry_rva) {
        return result;
    }

    ByteArray<chat_render_bytes.size()> chat{};
    ByteArray<label_draw_bytes.size()> label{};
    result.chat_bytes_match = read_native_field(module, chat_render_rva, chat) && chat == chat_render_bytes;
    result.label_bytes_match = read_native_field(module, label_draw_rva, label) && label == label_draw_bytes;
    result.state = ObservationState::dl_candidate;
    return result;
}

Observation observe_loaded_client() noexcept {
    ModuleReference reference;

    if (!GetModuleHandleExW(0, L"samp.dll", &reference.module)) {
        return {};
    }

    return observe_client_image(reference.module);
}
bool file_hash_matches(HMODULE module, const char* expected_hex_digest) noexcept {
    std::array<wchar_t, 32768> path{};
    const DWORD path_length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));

    if (!path_length || path_length >= path.size()) {
        return false;
    }

    const HANDLE file = CreateFileW(path.data(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);

    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }

    const Common::ScopeExit close_file([file]() noexcept {
        CloseHandle(file);
    });

    std::array<UCHAR, 32> digest{};
    DWORD object_size = 0, property_bytes_read = 0;
    BCRYPT_ALG_HANDLE algorithm = nullptr;

    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) {
        return false;
    }

    const Common::ScopeExit close_algorithm([algorithm]() noexcept {
        BCryptCloseAlgorithmProvider(algorithm, 0);
    });

    if (BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&object_size), sizeof(object_size), &property_bytes_read, 0) < 0) {
        return false;
    }

    std::array<UCHAR, 1024> hash_object{};

    if (object_size > hash_object.size()) {
        return false;
    }

    BCRYPT_HASH_HANDLE hash = nullptr;

    if (BCryptCreateHash(algorithm, &hash, hash_object.data(), object_size, nullptr, 0, 0) < 0) {
        return false;
    }

    const Common::ScopeExit destroy_hash([hash]() noexcept {
        BCryptDestroyHash(hash);
    });

    std::array<UCHAR, 32768> buffer{};

    for (;;) {
        DWORD bytes_read = 0;

        if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &bytes_read, nullptr)) {
            return false;
        }

        if (!bytes_read) {
            break;
        }

        if (BCryptHashData(hash, buffer.data(), bytes_read, 0) < 0) {
            return false;
        }
    }

    if (BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0) {
        return false;
    }

    constexpr char hex[] = "0123456789abcdef";
    std::array<char, 65> actual_hex_digest{};

    for (Size byte_index = 0; byte_index < digest.size(); ++byte_index) {
        actual_hex_digest[byte_index * 2] = hex[digest[byte_index] >> 4];
        actual_hex_digest[byte_index * 2 + 1] = hex[digest[byte_index] & 15];
    }

    return std::strcmp(actual_hex_digest.data(), expected_hex_digest) == 0;
}

static bool common_sites_match(HMODULE module) noexcept {
    if (!matches_live_bytes(module, fonts_lost_rva, fonts_lost_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, fonts_reset_rva, fonts_reset_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, font_description_rva, font_description_bytes)) {
        return false;
    }

    return matches_live_bytes(module, font_metrics_rva, font_metrics_bytes);
}

static bool label_sites_match(HMODULE module) noexcept {
    if (!matches_live_bytes(module, label_draw_rva, label_draw_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, little_draw_rva, little_draw_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, label_begin_rva, label_begin_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, label_end_rva, label_end_bytes)) {
        return false;
    }

    return matches_live_bytes(module, label_font_call_rva, label_font_call_bytes);
}

static bool chat_sites_match(HMODULE module) noexcept {
    if (!matches_live_bytes(module, chat_render_rva, chat_render_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, chat_add_rva, chat_add_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, chat_entry_rva, chat_entry_bytes)) {
        return false;
    }

    if (!matches_live_bytes(module, chat_direct_call_rva, chat_direct_call_bytes)) {
        return false;
    }

    return matches_live_bytes(module, chat_cached_call_rva, chat_cached_call_bytes);
}

static bool game_layout_matches(UPtr loaded_base, const IMAGE_NT_HEADERS32& nt) noexcept {
    // Native operands and the GTA message-loop sites require this fixed layout
    return loaded_base == game_image_base && nt.OptionalHeader.ImageBase == game_image_base &&
        nt.OptionalHeader.SizeOfImage >= gta_screen_width_rva + sizeof(int);
}

static bool is_compatible_game(HMODULE module) noexcept {
    IMAGE_NT_HEADERS32 nt{};

    if (!read_image_headers(module, nt)) {
        Logger::write(Logger::Level::warning, "Client", "GTA image is not a readable x86 PE, hooks disabled.");
        return false;
    }

    if (!game_layout_matches(reinterpret_cast<UPtr>(module), nt)) {
        Logger::write(Logger::Level::warning, "Client", "GTA image base or required address range is incompatible, hooks disabled.");
        return false;
    }

    int screen_width_px = 0;

    if (!read_native_field(module, gta_screen_width_rva, screen_width_px)) {
        Logger::write(Logger::Level::warning, "Client", "GTA screen-width address is unavailable, hooks disabled.");
        return false;
    }

    return true;
}

static bool is_compatible_dl_client(HMODULE module) noexcept {
    if (observe_client_image(module).state != ObservationState::dl_candidate) {
        Logger::write(Logger::Level::warning, "Client", "Loaded SA-MP image is not the supported DL-R1 candidate.");
        return false;
    }

    if (GetModuleHandleW(L"omp-client.dll")) {
        Logger::write(Logger::Level::warning, "Client", "omp-client.dll is loaded, this configuration remains native.");
        return false;
    }

    return common_sites_match(module);
}

static bool hook_call_succeeded(int status, const char* operation, UPtr rva) noexcept {
    if (status == MH_OK) {
        return true;
    }

    std::array<char, 256> diagnostic{};

    if (rva != 0) {
        std::snprintf(
            diagnostic.data(),
            diagnostic.size(),
            "%s at samp.dll+0x%08lx: %s",
            operation,
            static_cast<unsigned long>(rva),
            MH_StatusToString(static_cast<MH_STATUS>(status)));
    } else {
        std::snprintf(diagnostic.data(), diagnostic.size(), "%s: %s", operation, MH_StatusToString(static_cast<MH_STATUS>(status)));
    }

    Logger::write_code(Logger::Level::error, "Hooks", diagnostic.data(), static_cast<U32>(status));
    return false;
}

static void* hook_address(const Session& session, const HookBinding& hook) noexcept {
    return hook.target ? hook.target : reinterpret_cast<void*>(session.module_base + hook.rva);
}

bool HookSet::create(Session& session, HookBinding hook) {
    if (count == entries.size()) {
        Logger::write(Logger::Level::error, "Hooks", "Hook capacity exhausted, group rejected.");
        return false;
    }

    if (!hook_call_succeeded(MH_CreateHook(hook_address(session, hook), hook.replacement, hook.original), "MH_CreateHook", hook.rva)) {
        return false;
    }

    entries[count++] = hook;
    return true;
}

void HookSet::rollback(Session& session, Size start) noexcept {
    while (count > start) {
        MH_RemoveHook(hook_address(session, entries[--count]));
    }
}

static bool register_native_hooks(Session& session, HookSet& hooks) {
    if (!register_device_hooks(session, hooks)) {
        hooks.rollback(session, 0);
        return false;
    }

    register_label_hooks(session, hooks);
    register_extension_label_hooks(session, hooks);
    register_chat_hooks(session, hooks);
    register_window_hooks(session, hooks);
    register_input_hooks(session, hooks);
    register_dialog_hooks(session, hooks);
    register_extension_dialog_hooks(session, hooks);
    return true;
}

static bool disable_native_hooks(Session& session, const HookSet& hooks) noexcept {
    if (hooks.count == 0) {
        return true;
    }

    bool queued = true;

    for (Size i = 0; i < hooks.count; ++i) {
        const auto& hook = hooks.entries[i];
        const auto status = MH_QueueDisableHook(hook_address(session, hook));

        if (!hook_call_succeeded(status, "MH_QueueDisableHook", hook.rva)) {
            queued = false;
        }
    }

    // Do not apply a partially cancelled queue: a failed entry may still request enable
    if (queued && hook_call_succeeded(MH_ApplyQueued(), "MH_ApplyQueued(cleanup)", 0)) {
        return true;
    }

    Logger::write(Logger::Level::warning, "Hooks", "Batch hook cleanup unavailable, attempting individual disable.");
    bool disabled = true;

    for (Size i = 0; i < hooks.count; ++i) {
        const auto& hook = hooks.entries[i];
        auto* target = hook_address(session, hook);

        // Retry queue cancellation even for disabled hooks, MH_DisableHook alone
        // leaves their pending enable request intact when it returns MH_ERROR_DISABLED
        const bool queue_cancelled = hook_call_succeeded(MH_QueueDisableHook(target), "MH_QueueDisableHook(fallback)", hook.rva);
        const auto status = MH_DisableHook(target);

        // A successful state change also clears MinHook's queued enable flag.
        if (status == MH_OK || (status == MH_ERROR_DISABLED && queue_cancelled)) {
            continue;
        }

        if (status != MH_ERROR_DISABLED) {
            hook_call_succeeded(status, "MH_DisableHook(fallback)", hook.rva);
        }

        disabled = false;
    }

    return disabled;
}

static bool activate_native_hooks(Session& candidate, HMODULE client_module, const HookSet& hooks) {
    bool activation_succeeded = candidate.features.labels || candidate.features.chat || candidate.features.input || candidate.features.dialog;
    candidate.published = true;
    active_session = &candidate;
    HMODULE pinned = nullptr;

    if (activation_succeeded) {
        constexpr DWORD pin_flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN;

        if (!GetModuleHandleExW(pin_flags, reinterpret_cast<LPCWSTR>(&install), &pinned)) {
            const DWORD error_code = GetLastError();
            Logger::write_code(Logger::Level::error, "Hooks", "GetModuleHandleExW(PIN SAVi)", error_code);
            activation_succeeded = false;
        } else if (!GetModuleHandleExW(pin_flags, reinterpret_cast<LPCWSTR>(client_module), &pinned)) {
            const DWORD error_code = GetLastError();
            Logger::write_code(Logger::Level::error, "Hooks", "GetModuleHandleExW(PIN samp.dll)", error_code);
            activation_succeeded = false;
        }
    }

    if (activation_succeeded) {
        for (Size i = 0; i < hooks.count; ++i) {
            const auto& hook = hooks.entries[i];
            const auto status = MH_QueueEnableHook(hook_address(candidate, hook));

            if (!hook_call_succeeded(status, "MH_QueueEnableHook", hook.rva)) {
                activation_succeeded = false;
                break;
            }
        }
    }

    if (activation_succeeded) {
        activation_succeeded = hook_call_succeeded(MH_ApplyQueued(), "MH_ApplyQueued", 0);
    }

    if (!activation_succeeded && !disable_native_hooks(candidate, hooks)) {
        Logger::write(Logger::Level::error, "Hooks", "Hook cleanup incomplete, published runtime and original trampolines retained.");
    }

    return activation_succeeded;
}

// Verification, installation and activation

bool install(Session& session) noexcept {
    const auto& options = session.options;
    const auto initial_report = [](bool enabled) {
        return FeatureReport{
            enabled ? FeatureState::unsupported : FeatureState::disabled,
            enabled ? "GTA layout, DL-R1 profile or required sites unavailable" : "disabled by configuration"};
    };
    session.report = {
        initial_report(options.enabled && options.chat),
        initial_report(options.enabled && options.input),
        initial_report(options.enabled && options.labels),
        initial_report(options.enabled && options.dialog)};

    if (!options.enabled || (!options.labels && !options.chat && !options.input && !options.dialog)) {
        Logger::write(Logger::Level::info, "Config", "Unicode surfaces disabled by configuration.");
        return false;
    }

    try {
        ModuleReference reference;

        if (!GetModuleHandleExW(0, L"samp.dll", &reference.module)) {
            const DWORD error_code = GetLastError();
            Logger::write_code(Logger::Level::warning, "Client", "GetModuleHandleExW(samp.dll), plugin inactive", error_code);
            return false;
        }

        if (!is_compatible_game(GetModuleHandleW(nullptr)) || !is_compatible_dl_client(reference.module)) {
            Logger::write(Logger::Level::warning, "Client", "Host layout, profile or live code is incompatible, Unicode remains native.");
            return false;
        }

        auto* candidate = &session;
        candidate->features.labels = options.labels && label_sites_match(reference.module);
        candidate->features.chat = options.chat && chat_sites_match(reference.module);
        candidate->features.dialog = options.dialog && dialog_sites_match(reference.module);
        candidate->features.input = options.input;

        for (const auto& site : input_sites) {
            if (candidate->features.input && !matches_live_bytes(reference.module, site.rva, site.bytes)) {
                candidate->features.input = false;
            }
        }

        if (candidate->features.input) {
            const auto game = GetModuleHandleW(nullptr);
            void* peek = nullptr;
            void* dispatch = nullptr;
            candidate->features.input = matches_live_bytes(game, Gta::peek_call_rva, Gta::peek_call_bytes, "gta_sa.exe") &&
                matches_live_bytes(game, Gta::dispatch_call_rva, Gta::dispatch_call_bytes, "gta_sa.exe") &&
                read_native_field(game, Gta::peek_import_rva, peek) && peek == reinterpret_cast<void*>(&PeekMessageA) &&
                read_native_field(game, Gta::dispatch_import_rva, dispatch) && dispatch == reinterpret_cast<void*>(&DispatchMessageA);
            // The callback's absolute netgame operand is relocated with samp.dll.
            auto default_bytes = DlR1::default_command_bytes;
            const auto netgame_address = reinterpret_cast<UPtr>(reference.module) + DlR1::netgame_pointer_rva;
            std::memcpy(default_bytes.data() + 1, &netgame_address, sizeof(netgame_address));
            candidate->features.input &= matches_live_bytes(reference.module, default_command_rva, default_bytes);
            auto window_bytes = DlR1::window_proc_bytes;
            const auto state_address = reinterpret_cast<UPtr>(reference.module) + DlR1::window_state_pointer_rva;
            std::memcpy(window_bytes.data() + 1, &state_address, sizeof(state_address));
            candidate->features.input &= matches_live_bytes(reference.module, native_window_proc_rva, window_bytes);
        }

        if (candidate->features.dialog) {
            const auto game = GetModuleHandleW(nullptr);
            void* peek = nullptr;
            void* dispatch = nullptr;
            auto window_bytes = DlR1::window_proc_bytes;
            const auto state_address = reinterpret_cast<UPtr>(reference.module) + DlR1::window_state_pointer_rva;
            std::memcpy(window_bytes.data() + 1, &state_address, sizeof(state_address));
            candidate->features.dialog = matches_live_bytes(reference.module, native_window_proc_rva, window_bytes) &&
                matches_live_bytes(reference.module, input_refresh_rva, DlR1::input_refresh_bytes) &&
                matches_live_bytes(game, Gta::peek_call_rva, Gta::peek_call_bytes, "gta_sa.exe") &&
                matches_live_bytes(game, Gta::dispatch_call_rva, Gta::dispatch_call_bytes, "gta_sa.exe") &&
                read_native_field(game, Gta::peek_import_rva, peek) && peek == reinterpret_cast<void*>(&PeekMessageA) &&
                read_native_field(game, Gta::dispatch_import_rva, dispatch) && dispatch == reinterpret_cast<void*>(&DispatchMessageA);
        }

        candidate->long_messages = candidate->features.chat && matches_live_bytes(reference.module, chat_message_rva, DlR1::chat_message_bytes) &&
            matches_live_bytes(reference.module, chat_prepare_rva, DlR1::chat_prepare_bytes) &&
            matches_live_bytes(reference.module, DlR1::chat_text_rva, DlR1::chat_text_bytes);

        if (!candidate->features.labels && !candidate->features.chat && !candidate->features.input && !candidate->features.dialog) {
            Logger::write(Logger::Level::warning, "Client", "No surface has verified live sites, original paths retained.");
            return false;
        }

        candidate->module_base = reinterpret_cast<UPtr>(reference.module);

        if (SAMP::GetBase() != candidate->module_base) {
            Logger::write(Logger::Level::warning, "Client", "SAMP-API module base differs from the verified DL-R1 image, hooks disabled.");
            return false;
        }

        const auto verified_report = [](bool enabled, FeatureReport& report) {
            if (enabled) {
                report = {FeatureState::failed, "hook installation unavailable"};
            }
        };
        verified_report(candidate->features.chat, session.report.chat);
        verified_report(candidate->features.input, session.report.input);
        verified_report(candidate->features.labels, session.report.labels);
        verified_report(candidate->features.dialog, session.report.dialog);
        const auto minhook_status = MH_Initialize();

        if (minhook_status != MH_OK && minhook_status != MH_ERROR_ALREADY_INITIALIZED) {
            hook_call_succeeded(minhook_status, "MH_Initialize", 0);
            return false;
        }

        HookSet hooks;

        if (!register_native_hooks(*candidate, hooks)) {
            Logger::write(Logger::Level::error, "Hooks", "Device hooks unavailable, original paths retained.");
            return false;
        }

        // Activation publishes runtime before enabling hooks. Keep it alive even
        // if activation fails, callbacks may already hold this published state.

        if (!activate_native_hooks(*candidate, reference.module, hooks)) {
            Logger::write(Logger::Level::error, "Hooks", "Hook installation failed, Unicode remains inactive.");
            return false;
        }

        candidate->hooks_are_active.store(true, std::memory_order_release);

        if (session.features.chat) {
            session.report.chat = {FeatureState::active, "verified DL-R1 hooks active"};
        }

        if (session.features.input) {
            session.report.input = {FeatureState::active, "verified DL-R1 hooks active"};
        }

        if (session.features.labels) {
            session.report.labels = {FeatureState::active, "verified DL-R1 hooks active"};
        }

        if (session.features.dialog) {
            session.report.dialog = {FeatureState::active, "verified DL-R1 dialog hooks active"};
        }

        Logger::write(Logger::Level::info, "Hooks", candidate->features.dialog ? "Verified DL-R1 dialog hooks active." : "Dialogs remain native.");
        Logger::write(Logger::Level::info, "Hooks", candidate->features.labels ? "Verified DL-R1 label hooks active." : "Labels remain native.");
        Logger::write(Logger::Level::info, "Hooks", candidate->features.chat ? "Verified DL-R1 chat hooks active." : "Chat remains native.");
        Logger::write(Logger::Level::info, "Hooks", candidate->features.input ? "Verified DL-R1 Unicode input hooks active." : "Input remains native.");
        return true;
    } catch (...) {
        Logger::write(Logger::Level::error, "Client", "Unicode initialization unavailable, original paths retained.");
        return false;
    }
}

} // namespace SAVi::Client

#if defined(SAVI_BUILD_TESTS)
namespace SAVi::Fixtures {
bool compatible_dl_client_for_fixture(HMODULE module) noexcept {
    return Client::is_compatible_dl_client(module);
}

bool game_layout_for_fixture(UPtr loaded_base, const IMAGE_NT_HEADERS32& nt) noexcept {
    return Client::game_layout_matches(loaded_base, nt);
}

Client::Session* exchange_input_session(Client::Session* session) noexcept {
    auto* previous = Client::active_session;
    Client::active_session = session;
    return previous;
}

} // namespace SAVi::Fixtures
#endif

#if defined(SAVI_BUILD_TESTS)
#include "client_test_access.hpp"

namespace SAVi::Fixtures {
bool activate_hooks_for_fixture(Client::Session& session, HMODULE module, const Client::HookSet& hooks) {
    return Client::activate_native_hooks(session, module, hooks);
}

bool disable_hooks_for_fixture(Client::Session& session, const Client::HookSet& hooks) noexcept {
    return Client::disable_native_hooks(session, hooks);
}

HMODULE exchange_extension_module(HMODULE module) noexcept {
    const auto previous = Client::pinned_extension_module;
    Client::pinned_extension_module = module;
    return previous;
}

} // namespace SAVi::Fixtures
#endif
