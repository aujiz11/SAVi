#pragma once

#include "common/types.hpp"
#include "client.hpp"
#include "text.hpp"
#include <array>

namespace SAVi::Fixtures {
struct InputAccess;
}

namespace SAVi::UnicodeInput {

using Unicode::TextStatus;
inline constexpr Size byte_limit = 255;

class InputBuffer {
    public:
    explicit InputBuffer(Size limit) noexcept : byte_limit_(limit) {}

    const std::wstring& text() const noexcept {
        return text_;
    }
    Size caret() const noexcept {
        return caret_;
    }
    Size anchor() const noexcept {
        return anchor_;
    }
    void select(Size caret, Size anchor) noexcept;
    TextStatus replace(std::wstring_view insertion) noexcept;
    TextStatus assign(std::wstring_view text) noexcept;
    void erase(bool backward) noexcept;
    void move(bool backward, bool extend, bool word = false) noexcept;
    TextStatus begin_edit() noexcept;
    void finish_edit() noexcept;
    void cancel_edit() noexcept;
    void remember();
    void recall(bool backward);

    private:
    Size boundary(Size position) const noexcept;
    Size adjacent(Size position, bool backward) const noexcept;
    TextStatus reject_edit(TextStatus status) noexcept;

    Size byte_limit_;
    std::wstring text_;
    Size caret_ = 0;
    Size anchor_ = 0;
    std::array<std::wstring, 10> history_;
    Size history_size_ = 0;
    Size recall_index_ = 0;
    std::wstring saved_draft_;
    std::wstring checkpoint_;
    Size checkpoint_caret_ = 0;
    Size checkpoint_anchor_ = 0;
    bool editing_ = false;
    TextStatus edit_status_ = TextStatus::ready;
};

bool copy_clipboard_text(const wchar_t* value, SIZE_T capacity_bytes, std::wstring& text);

class Feature {
    public:
    Feature(Client::Session& session, Client::InputBinding& binding, Unicode::RenderContext& rendering, const std::wstring& locale) noexcept
        : session_(session), binding_(binding), rendering_(rendering), locale_(locale) {}
    Feature(const Feature&) = delete;
    Feature& operator=(const Feature&) = delete;
    void open(void* owner) noexcept;
    void close(void* owner) noexcept;
    void process(void* owner) noexcept;
    bool recall(void* owner, bool backward) noexcept;
    bool message(HWND window, UINT message, WPARAM wparam, LPARAM lparam, LRESULT& result) noexcept;
    bool render(void* edit, IDirect3DDevice9* device, float elapsed) noexcept;
    void destroyed() noexcept;
    void chain_error() noexcept;
    void observe_key(WPARAM message, const KBDLLHOOKSTRUCT& key) noexcept;

    private:
    friend struct SAVi::Fixtures::InputAccess;

    enum class Phase {
        closed,
        opening,
        editing,
        blocked
    };

    struct State {
        InputBuffer buffer{byte_limit};
        Phase phase = Phase::closed;
        bool rendering_available = false;
        bool composing = false;
        bool block_enter = false;
        bool dragging = false;
        HHOOK keyboard_hook = nullptr;
        unsigned modifiers = 0;
        bool injected_backspace = false;
        bool hardware_backspace = false;
        bool replacement_pending = false;
        wchar_t high_surrogate = 0;
        std::wstring composition;
        Size composition_caret = 0;
        std::shared_ptr<const Unicode::PreparedText> layout;
        float origin_x = 0;
        float origin_y = 0;
        float scroll_x = 0;
        RECT clip{};
        std::string error;
        ULONGLONG error_until = 0;
    };

    bool input_active() noexcept;
    void input_error(const char* message) noexcept;
    void block_input(const char* reason) noexcept;
    bool prepare_input() noexcept;
    bool project_input() noexcept;
    bool replace_input(std::wstring_view text) noexcept;
    void input_character(U32 scalar) noexcept;
    void input_ime_composition(HWND window, LPARAM flags);
    void submit_input(void* owner);
    bool handle_input_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam, LRESULT& result);
    void input_click(LPARAM position, bool extend) noexcept;
    bool copy_input_selection(HWND window) noexcept;
    Unicode::StyledText input_display_text(Size& caret);
    bool draw_input(void* edit, IDirect3DDevice9* device, float elapsed);

    Client::Session& session_;
    Client::InputBinding& binding_;
    Unicode::RenderContext& rendering_;
    const std::wstring& locale_;
    State state_;
};

} // namespace SAVi::UnicodeInput
