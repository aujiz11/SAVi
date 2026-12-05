#pragma once
#include "config.hpp"
#include "renderer.hpp"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace SAVi::UnicodeChat {
    class Feature;
}

namespace SAVi::UnicodeInput {
    class Feature;
}

namespace SAVi::UnicodeLabels {
    class Feature;
}

namespace SAVi::Client {
struct Session;
enum class ObservationState {
    not_loaded,
    unknown,
    dl_candidate
};

struct Observation {
    ObservationState state = ObservationState::not_loaded;
    std::uint32_t timestamp = 0;
    std::uint32_t image_size = 0;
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
    FeatureReport chat, input, labels;
};

Observation observe_loaded_client() noexcept;

bool install(Session& session) noexcept;

// Chat Window
inline constexpr std::size_t native_chat_row_limit = 100;
inline constexpr std::size_t chat_text_byte_limit = 144;
inline constexpr std::size_t chat_capture_byte_limit = 255;
inline constexpr std::size_t chat_prefix_byte_limit = 24;
inline constexpr std::size_t native_chat_split_byte = 72;
inline constexpr std::size_t native_split_space_tolerance = 12;

// Lossless owned object representation, including native reserved anchor bytes
struct ChatRow {
    std::array<std::byte, 0xfc> storage{};
    int type() const noexcept;
    DWORD text_color() const noexcept;
    DWORD prefix_color() const noexcept;
    std::int32_t timestamp() const noexcept;
    const char* prefix() const noexcept;
    const char* text() const noexcept;
};

using ChatSnapshot = std::array<ChatRow, native_chat_row_limit>;
bool chat_rows_match(const ChatRow& left, const ChatRow& right) noexcept;
bool chat_history_matches(const ChatSnapshot& left, const ChatSnapshot& right) noexcept;
bool view_chat_row_text(const ChatRow& row, std::string_view& result) noexcept;
bool view_chat_prefix(const ChatRow& row, std::string_view& result) noexcept;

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

// Chat Input
struct InputBinding {
    void* owner = nullptr;
    void* edit = nullptr;
    HWND window = nullptr;
    WNDPROC previous = nullptr;
    WNDPROC restore = nullptr;
    bool restore_unicode = false;
    HMODULE chain_module = nullptr;
    WNDPROC downstream = nullptr;
    std::atomic<DWORD> thread_id{0};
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

bool input_enabled(void* owner) noexcept;
bool read_input_edit(void* owner, void*& edit) noexcept;
bool owns_input_window(const InputBinding& binding) noexcept;
InputAttachResult attach_input_window(Session& session, InputBinding& binding) noexcept;
InputAttachResult attach_input_window(InputBinding& binding, HWND window, WNDPROC expected) noexcept;
bool rollback_input_window(InputBinding& binding) noexcept;
bool project_input(const Session& session, InputBinding& binding, const std::wstring& text, std::size_t caret, std::size_t anchor) noexcept;
void close_input(void* owner);
void scroll_chat_to_bottom();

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

const char* prepare_submission(const Session& session, void* owner, const std::string& bytes, InputSubmission& submission);
void dispatch_submission(void* owner, const std::string& bytes, const InputSubmission& submission);
bool read_input_render_context(const Session& session, void* edit, const std::wstring& locale, InputRenderContext& context);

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

bool input_sprite_matches(void* sprite, IDirect3DDevice9* device);

// 3D Labels
inline constexpr std::size_t label_byte_limit = 2047;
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

struct Session {
    explicit Session(const Config::Options& requested) noexcept : options(requested) {}
    const Config::Options& options;
    struct Capabilities {
        bool chat = false;
        bool input = false;
        bool labels = false;
    } features;
    InstallReport report;
    std::uintptr_t module_base = 0;
    std::atomic_bool hooks_are_active{false};
    bool published = false;
    bool long_messages = false;
    UnicodeChat::Feature* chat = nullptr;
    UnicodeInput::Feature* input = nullptr;
    UnicodeLabels::Feature* labels = nullptr;
    Unicode::RenderContext* rendering = nullptr;
    InputBinding input_binding;
};

} // namespace SAVi::Client
