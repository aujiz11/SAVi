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
#include "config.hpp"
#include "renderer.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <string_view>

#include <imm.h>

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

// Chat history and drawing

inline constexpr Size native_chat_row_limit = 100;
inline constexpr Size chat_text_byte_limit = 144;
inline constexpr Size chat_capture_byte_limit = 255;
inline constexpr Size chat_prefix_byte_limit = 24;
inline constexpr Size native_chat_split_byte = 72;
inline constexpr Size native_split_space_tolerance = 12;

// Lossless owned object representation, including native reserved anchor bytes
struct ChatRow {
    std::array<std::byte, 0xfc> storage{};

    int type() const noexcept;
    DWORD text_color() const noexcept;
    DWORD prefix_color() const noexcept;
    I32 timestamp() const noexcept;
    const char* prefix() const noexcept;
    const char* text() const noexcept;
};

using ChatSnapshot = std::array<ChatRow, native_chat_row_limit>;
struct ChatInsertion {
    void* owner;
    int entry_type;
    const char* text;
    const char* prefix;
    DWORD text_color;
    DWORD prefix_color;
};

struct ChatViewport {
    DWORD visible_row_count = 0;
    int mode = 0;
    bool timestamps_enabled = false;
    void* fonts = nullptr;
    void* sprite = nullptr;
    int line_height_px = 0;
    int timestamp_width_px = 0;
    int first_visible_row = 0;
};

enum class DrawResult {
    use_native_draw,
    suppress_native_draw
};

bool chat_rows_match(const ChatRow& left, const ChatRow& right) noexcept;
bool chat_history_matches(const ChatSnapshot& left, const ChatSnapshot& right) noexcept;
bool view_chat_row_text(const ChatRow& row, std::string_view& result) noexcept;
bool view_chat_prefix(const ChatRow& row, std::string_view& result) noexcept;

bool read_chat_history(void* owner, ChatSnapshot& snapshot) noexcept;
bool read_chat_viewport(void* owner, ChatViewport& viewport) noexcept;
bool read_chat_text_style(const Session& session, void* fonts, int mode, const std::wstring& locale, Unicode::TextStyle& style);
bool copy_chat_text(const char* source, std::array<char, 256>& storage, std::string_view& text) noexcept;
bool copy_chat_prefix(const char* source, std::array<char, 25>& storage, std::string_view& text) noexcept;
void insert_chat(const ChatInsertion& insertion) noexcept;
void prepare_long_chat(void* owner, DWORD color, char* text);
bool measure_chat_prefix(const ChatViewport& viewport, const ChatRow& row, int& width);
void draw_native_chat_row(void* owner, const ChatViewport& viewport, const ChatRow& row, const std::string& timestamp, int prefix_width, RECT rect);
void write_chat_bottom(void* owner, LONG bottom) noexcept;

// Window ownership and chat input

struct WindowBinding {
    HWND window = nullptr;
    WNDPROC previous = nullptr;
    WNDPROC restore = nullptr;
    bool restore_unicode = false;
    HMODULE chain_module = nullptr;
    WNDPROC downstream = nullptr;
    std::atomic<DWORD> thread_id{0};
    HHOOK keyboard_hook = nullptr;
    unsigned keyboard_users = 0;
};

struct InputBinding {
    void* owner = nullptr;
    void* edit = nullptr;
};

enum class InputAttachState {
    attached,
    already_attached,
    unavailable,
    wrong_thread,
    unexpected_procedure,
    unverified_chain,
    chain_changed,
    win32_failure
};

struct InputAttachResult {
    InputAttachState state = InputAttachState::unavailable;
    DWORD error = ERROR_SUCCESS;

    bool ready() const noexcept;
    const char* reason() const noexcept;
};

struct InputRenderContext {
    RECT text_rect{};
    void* sprite = nullptr;
    Unicode::TextStyle style;
    std::array<DWORD, 4> colors{};
};

enum class TextInputOwner {
    chat,
    dialog
};

enum class InputRoute {
    local_command,
    server_command,
    chat
};

struct InputSubmission {
    InputRoute route = InputRoute::chat;
    void(__cdecl* handler)(const char*) = nullptr;
    std::string parameters;
};

enum class InputFrameResult {
    unavailable,
    failed,
    ready
};

class InputFrame {
    public:
    InputFrame(void* edit, const InputRenderContext& context) noexcept : edit_(edit), sprite_(context.sprite), colors_(context.colors) {}
    ~InputFrame() noexcept;
    InputFrame(const InputFrame&) = delete;
    InputFrame& operator=(const InputFrame&) = delete;

    InputFrameResult draw(IDirect3DDevice9* device, float elapsed);

    private:
    void* edit_;
    void* sprite_;
    std::array<DWORD, 4> colors_;
    void* target_ = nullptr;
};

bool owns_input_window(const WindowBinding& binding) noexcept;
InputAttachResult attach_input_window(Session& session, InputBinding& binding) noexcept;
InputAttachResult attach_window(Session& session, IDirect3DDevice9* device) noexcept;
InputAttachResult attach_input_window(WindowBinding& binding, HWND window, WNDPROC expected) noexcept;
bool rollback_input_window(WindowBinding& binding) noexcept;

HHOOK start_keyboard_observer(Session& session, TextInputOwner owner) noexcept;
void stop_keyboard_observer(Session& session, TextInputOwner owner) noexcept;

bool copy_clipboard_text(const wchar_t* value, SIZE_T capacity_bytes, Size unit_limit, std::wstring& text);
bool read_clipboard_text(HWND window, Size unit_limit, std::wstring& text);
bool write_clipboard_text(HWND window, std::wstring_view text);
bool read_ime_string(HIMC context, DWORD kind, std::wstring& text);

bool input_enabled(void* owner) noexcept;
bool read_input_edit(void* owner, void*& edit) noexcept;

bool project_input(const Session& session, InputBinding& binding, const std::wstring& text, Size caret, Size anchor) noexcept;
void close_input(void* owner);
void scroll_chat_to_bottom();

const char* prepare_submission(const Session& session, void* owner, const std::string& bytes, InputSubmission& submission);
void dispatch_submission(void* owner, const std::string& bytes, const InputSubmission& submission);
bool read_input_render_context(const Session& session, void* edit, const std::wstring& locale, InputRenderContext& context);

bool input_sprite_matches(void* sprite, IDirect3DDevice9* device);

// Dialog capture, layout and replies

struct DialogRequest {
    void* owner = nullptr;
    int id = -1;
    int style = 0;
    bool server_side = false;
    std::string caption, body, button1, button2;
};

struct DialogView {
    void* owner = nullptr;
    void* gui = nullptr;
    void* edit = nullptr;
    void* list = nullptr;
    void* body_font = nullptr;
    IDirect3DDevice9* device = nullptr;
    RECT rect{};
    int caption_height = 0;
    int button_height = 0;
    int edit_height = 0;
    RECT list_text_rect{};
    std::array<int, 4> column_widths{};
    int selected_row = -1;
    int id = -1;
    int style = 0;
    bool active = false;
    bool obscured = false;
};

struct DialogTextDraw {
    void* font = nullptr;
    void* sprite = nullptr;
    const char* text = nullptr;
    int count = -1;
    RECT rect{};
    DWORD flags = 0;
    DWORD color = 0xffffffff;
    bool shadow = false;
    bool body = false;
};

struct DialogLayout {
    int width = 0;
    int height = 0;
    int button_width = 100;
    int body_height = 0;
    int header_height = 0;
    std::array<int, 4> column_widths{};
};

struct DialogResponse {
    int id = -1;
    int selected_row = -1;
    char button = 0;
    U64 generation = 0;
    std::string bytes;
};

bool read_dialog_view(const Session& session, void* owner, DialogView& view) noexcept;
bool dialog_edit_focused(void* edit) noexcept;
bool read_dialog_style(const Session& session, void* font, const std::wstring& locale, Unicode::TextStyle& style) noexcept;
bool read_dialog_font(const Session& session, void* gui, unsigned index, void*& font) noexcept;
bool copy_dialog_text(const char* source, Size limit, std::string& text);
bool apply_dialog_layout(const Session& session, const DialogView& view, const DialogLayout& layout) noexcept;
bool synchronize_dialog_rows(
    const Session& session, const DialogView& view, const std::vector<std::vector<std::string>>& rows, const std::vector<std::string>& headers) noexcept;
void close_dialog(void* owner, char button);

// Projected labels

inline constexpr Size label_byte_limit = 2047;
struct LabelDraw {
    void* fonts;
    void* sprite;
    const char* text;
    RECT rect;
    DWORD color;
    BOOL shadow;
};

bool copy_label_text(const char* text, std::array<char, label_byte_limit + 1>& storage, std::string_view& bytes) noexcept;
bool read_label_style(const Session& session, void* fonts, BOOL shadow, const std::wstring& locale, Unicode::TextStyle& style);

// Native sprite submission

bool read_screen_sprite_device(void* sprite, Microsoft::WRL::ComPtr<IDirect3DDevice9>& device) noexcept;
HRESULT draw_sprite(void* sprite, IDirect3DTexture9* texture, float x, float y);
HRESULT flush_sprite(void* sprite);

// Session state and feature bindings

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
