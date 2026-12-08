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

#include "unicode/dialog/model.hpp"

#include <utility>

namespace SAVi::UnicodeDialog {
namespace {

bool valid_text(const std::string& bytes, Size limit) {
    return Unicode::decode_text(bytes, 0xffffffff, limit).status == Unicode::TextStatus::ready;
}

std::vector<std::string> fields(std::string_view line) {
    std::vector<std::string> result;

    while (!line.empty()) {
        const auto start = line.find_first_not_of('\t');

        if (start == line.npos) {
            result.emplace_back();
            break;
        }

        line.remove_prefix(start);
        const auto end = line.find('\t');
        result.emplace_back(line.substr(0, end));

        if (end == line.npos) {
            break;
        }

        line.remove_prefix(end);
    }

    return result;
}

} // namespace

bool Model::editing() const noexcept {
    return request.style == 1 || request.style == 3;
}

bool Model::password() const noexcept {
    return request.style == 3;
}

bool Model::capture(UnicodeDialog::DialogRequest request, Model& model) noexcept {
    try {
        if (request.id < 0 || request.style < 0 || request.style > 5 || !valid_text(request.caption, 64) || !valid_text(request.body, 4095) ||
            !valid_text(request.button1, 255) || !valid_text(request.button2, 255)) {
            return false;
        }

        Model candidate;
        candidate.request = std::move(request);

        if (candidate.request.style == 2 || candidate.request.style >= 4) {
            std::string_view body = candidate.request.body;
            Size columns = 0;

            while (!body.empty()) {
                const auto end = body.find('\n');
                auto line = body.substr(0, end);

                if (!line.empty()) {
                    auto row = candidate.request.style == 2 ? std::vector<std::string>{std::string(line)} : fields(line);

                    if (row.empty() || row.size() > 4 || line.size() > 256) {
                        return false;
                    }

                    for (const auto& cell : row) {
                        if (!valid_text(cell, candidate.request.style == 2 ? 256 : 128)) {
                            return false;
                        }
                    }

                    if (!columns) {
                        columns = row.size();
                    }

                    if (row.size() > columns) {
                        return false;
                    }

                    if (candidate.request.style == 5 && candidate.headers.empty()) {
                        candidate.headers = std::move(row);
                    } else {
                        candidate.rows.push_back(std::move(row));
                    }
                }

                if (end == body.npos) {
                    break;
                }

                body.remove_prefix(end + 1);
            }
        }

        model = std::move(candidate);
        return true;
    } catch (...) {
        return false;
    }
}

bool Model::response(int selected, std::wstring_view draft, std::string& bytes) const noexcept {
    try {
        if (editing()) {
            auto encoded = Unicode::encode_text(draft, byte_limit);

            if (encoded.status != Unicode::TextStatus::ready) {
                return false;
            }

            bytes = std::move(encoded.bytes);
            return true;
        }

        bytes.clear();

        if (selected < 0 || static_cast<Size>(selected) >= rows.size()) {
            return true;
        }

        auto decoded = Unicode::decode_text(rows[selected].front(), 0xffffffff, 256);

        if (decoded.status != Unicode::TextStatus::ready) {
            return false;
        }

        // Match native color removal, truncating only at complete Unicode scalars
        auto& text = decoded.value.text;

        while (true) {
            auto encoded = Unicode::encode_text(text, byte_limit);

            if (encoded.status == Unicode::TextStatus::ready) {
                bytes = std::move(encoded.bytes);
                return true;
            }

            if (text.empty() || encoded.status != Unicode::TextStatus::too_long) {
                return false;
            }

            const auto unit = text.back();
            text.pop_back();

            if (unit >= 0xdc00 && unit <= 0xdfff && !text.empty()) {
                text.pop_back();
            }
        }
    } catch (...) {
        return false;
    }
}

} // namespace SAVi::UnicodeDialog
