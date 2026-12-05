#pragma once
#include "client.hpp"

namespace SAVi::UnicodeLabels {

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
