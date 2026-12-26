#pragma once

#include "gentest/detail/utf8.h"

#include <cstddef>
#include <string>
#include <string_view>

namespace gentest::runner {

// Case names, paths and messages can hold bytes that a report format forbids.
// One such byte makes readers reject the whole file, so replace only that byte.

// Replaces each malformed byte with U+FFFD, as the JSON reports do.
inline std::string repair_utf8(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t pos = 0; pos < text.size();) {
        const auto decoded = gentest::detail::decodeUtf8(text, pos);
        out.append(decoded.valid ? text.substr(pos, decoded.width) : std::string_view{"\xEF\xBF\xBD"});
        pos += decoded.width;
    }
    return out;
}

inline bool is_xml_char(char32_t code_point) {
    return code_point == 0x09 || code_point == 0x0A || code_point == 0x0D || (code_point >= 0x20 && code_point <= 0xD7FF) ||
           (code_point >= 0xE000 && code_point <= 0xFFFD) || (code_point >= 0x10000 && code_point <= 0x10FFFF);
}

// Replaces malformed bytes and characters that XML 1.0 cannot represent with '?'.
inline std::string sanitize_xml_text(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t pos = 0; pos < text.size();) {
        const auto decoded = gentest::detail::decodeUtf8(text, pos);
        if (decoded.valid && is_xml_char(decoded.code_point)) {
            out.append(text.substr(pos, decoded.width));
        } else {
            out.push_back('?');
        }
        pos += decoded.width;
    }
    return out;
}

} // namespace gentest::runner
