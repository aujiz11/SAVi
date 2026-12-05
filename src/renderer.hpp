#pragma once

#include "text.hpp"
#include "logger.hpp"

#include <windows.h>
#include <d2d1.h>
#include <d3d9.h>
#include <dwrite_2.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <string>
#include <vector>

namespace SAVi::Unicode {

struct TextStyle {
    std::wstring font_family = L"Segoe UI";
    std::wstring locale = L"en-us";
    float font_size = 18.0f;
    float max_width = 1024.0f;
    float max_height = 512.0f;
    float shadow_offset = 1.0f;
    float line_height = 0;
    float baseline = 0;
    unsigned font_weight = 400;
    std::uint32_t shadow_argb = 0xff000000u;
    bool wrap = false;
    bool centered = false;
    bool italic = false;
    bool outline = false;
    bool hit_testing = false;

    bool operator==(const TextStyle&) const = default;
};

struct PreparedText {
    struct Hit {
        float x = 0;
        float y = 0;
        float width = 0;
        float height = 0;
        std::uint32_t position = 0;
        std::uint32_t length = 0;
        bool trailing = false;
    };

    float origin_x = 0;
    float origin_y = 0;
    float advance_width = 0;
    float layout_height = 0;

    std::uint32_t width = 0;
    std::uint32_t height = 0;

    std::vector<std::uint32_t> line_ends;
    std::vector<std::uint32_t> cluster_ends;
    std::vector<std::uint8_t> pixels;

    bool hit_position(std::uint32_t position, Hit& hit) const noexcept;
    bool hit_point(float x, float y, Hit& hit) const noexcept;
    bool hit_range(std::uint32_t start, std::uint32_t length, std::vector<Hit>& hits) const noexcept;

    private:
    friend class Renderer;
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout_;
};

class Renderer {

public:
    struct UploadedText {
        std::shared_ptr<const PreparedText> prepared;
        IDirect3DTexture9* texture = nullptr;
    };

    static constexpr std::size_t cache_byte_limit = 16 * 1024 * 1024;
    static constexpr std::size_t cache_entry_limit = 64;

    Renderer() = default;
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    bool initialize() noexcept;

    std::shared_ptr<const PreparedText> prepare(const StyledText& text, const TextStyle& style) noexcept;
    UploadedText upload(const StyledText& text, const TextStyle& style, IDirect3DDevice9* device) noexcept;
    bool draw_screen(const UploadedText& text, IDirect3DDevice9* device, float x, float y, RECT clip, const std::vector<RECT>& selection, const RECT* caret) noexcept;

    void invalidate_device() noexcept;
    void clear_cache() noexcept;

    std::size_t cache_bytes() const noexcept {
        return cache_bytes_;
    }

private:
    struct CacheEntry {
        StyledText text;
        TextStyle style;
        std::shared_ptr<const PreparedText> prepared;
        std::size_t accounted_bytes = 0;
        Microsoft::WRL::ComPtr<IDirect3DTexture9> texture;
        std::size_t texture_bytes = 0;
    };

    void release() noexcept;
    std::shared_ptr<PreparedText> rasterize(const StyledText& text, const TextStyle& style);

    Logger::OnceNotice thread_notice_;
    Logger::OnceNotice initialization_notice_;
    Logger::OnceNotice input_notice_;
    Logger::OnceNotice raster_notice_;
    Logger::OnceNotice upload_notice_;
    Logger::OnceNotice budget_notice_;
    Logger::OnceNotice exception_notice_;

    DWORD render_thread_id_ = 0;
    bool com_apartment_owned_ = false;
    Microsoft::WRL::ComPtr<IDWriteFactory2> dwrite_factory_;
    Microsoft::WRL::ComPtr<IDWriteFontFallback> font_fallback_;
    Microsoft::WRL::ComPtr<ID2D1Factory> d2d_factory_;
    Microsoft::WRL::ComPtr<IWICImagingFactory> wic_factory_;
    Microsoft::WRL::ComPtr<IDirect3DDevice9> d3d_device_;

    std::list<CacheEntry> cache_;
    std::size_t cache_bytes_ = 0;
};

struct RenderContext {
    Renderer renderer;
    std::atomic<DWORD> render_thread_id{0};
    std::atomic_bool device_is_lost{false};
    Logger::OnceNotice thread_notice;
    bool claim_thread() noexcept;
    void lost() noexcept;
    void reset() noexcept;
};

} // namespace SAVi::Unicode
