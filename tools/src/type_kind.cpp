// Implementation of type classification and quoting helpers

#include "type_kind.hpp"

#include "render.hpp" // for escape_string

#include <algorithm>
#include <array>
#include <cctype>

namespace gentest::codegen {

namespace {

enum class PointerPolicy { Strip, Keep };

constexpr char kSingleQuote = '\'';

std::string normalize_impl(std::string_view sv, PointerPolicy policy) {
    std::string s(sv);
    auto        erase_all = [&](std::string_view needle) {
        std::string::size_type pos;
        while ((pos = s.find(needle)) != std::string::npos) {
            s.erase(pos, needle.size());
        }
    };

    for (std::string_view qualifier : std::array{
             std::string_view("const "),
             std::string_view(" const"),
             std::string_view("volatile "),
             std::string_view(" volatile"),
             std::string_view("&"),
             std::string_view("&&"),
         }) {
        erase_all(qualifier);
    }
    if (policy == PointerPolicy::Strip) {
        erase_all("*");
    }

    std::erase_if(s, [](unsigned char c) { return std::isspace(c) != 0; });
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string normalize(std::string_view sv) { return normalize_impl(sv, PointerPolicy::Strip); }
std::string normalize_keep_ptr(std::string_view sv) { return normalize_impl(sv, PointerPolicy::Keep); }

std::string_view trim_view(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return text;
}

bool is_string_literal(std::string_view token) {
    token = trim_view(token);
    if (token.size() >= 2 && token.front() == '"' && token.back() == '"')
        return true;
    if (token.size() >= 3 && (token[0] == 'L' || token[0] == 'u' || token[0] == 'U') && token[1] == '"' && token.back() == '"')
        return true;
    if (token.size() >= 4 && token[0] == 'u' && token[1] == '8' && token[2] == '"' && token.back() == '"')
        return true;
    return false;
}

// A literal that already fixes its own encoding or is a raw string: L"..",
// u8"..", u"..", U".." and every R"delim(...)delim" form.
bool is_prefixed_or_raw_string_literal(std::string_view token) {
    token = trim_view(token);
    if (token.size() < 3 || token.back() != '"' || token.front() == '"') {
        return false;
    }
    std::size_t prefix = 0;
    if (token.starts_with("u8")) {
        prefix = 2;
    } else if (token[0] == 'L' || token[0] == 'u' || token[0] == 'U') {
        prefix = 1;
    }
    if (prefix < token.size() && token[prefix] == 'R') {
        ++prefix;
    }
    return prefix > 0 && prefix + 1 < token.size() && token[prefix] == '"';
}

bool is_char_literal(std::string_view token) {
    token = trim_view(token);
    if (token.size() >= 3 && token.front() == '\'' && token.back() == '\'')
        return true;
    if (token.size() >= 4 && (token[0] == 'L' || token[0] == 'u' || token[0] == 'U') && token[1] == '\'' && token.back() == '\'')
        return true;
    if (token.size() >= 5 && token[0] == 'u' && token[1] == '8' && token[2] == '\'' && token.back() == '\'')
        return true;
    return false;
}

const char *char_literal_prefix(std::string_view type_name) {
    const std::string normalized = normalize(type_name);
    if (normalized == "wchar_t") {
        return "L";
    }
    if (normalized == "char8_t") {
        return "u8";
    }
    if (normalized == "char16_t") {
        return "u";
    }
    if (normalized == "char32_t") {
        return "U";
    }
    return "";
}

} // namespace

TypeKind classify_type(std::string_view type_name) {
    auto t = normalize(type_name);
    auto p = normalize_keep_ptr(type_name);
    if (t == "raw")
        return TypeKind::Raw;
    // String-like must be checked before plain Char so that pointers classify as strings
    if (t.find("string_view") != std::string::npos || t.find("string") != std::string::npos || p.find("char*") != std::string::npos ||
        p.find("wchar_t*") != std::string::npos || p.find("char8_t*") != std::string::npos || p.find("char16_t*") != std::string::npos ||
        p.find("char32_t*") != std::string::npos)
        return TypeKind::String;
    if (t == "char" || t == "wchar_t" || t == "char8_t" || t == "char16_t" || t == "char32_t")
        return TypeKind::Char;
    // Could detect integer/floating by exact names; leave as Other for now
    return TypeKind::Other;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
std::string quote_for_type(TypeKind kind, std::string_view token, std::string_view type_name) {
    switch (kind) {
    case TypeKind::String: {
        const bool raw = trim_view(token).starts_with('R') && is_prefixed_or_raw_string_literal(token);
        if (is_prefixed_or_raw_string_literal(token) && !raw)
            return std::string(token);
        auto        n      = normalize(type_name);
        auto        np     = normalize_keep_ptr(type_name);
        const char *prefix = "";
        if (n.find("wstring") != std::string::npos || n.find("wstring_view") != std::string::npos ||
            np.find("wchar_t*") != std::string::npos)
            prefix = "L";
        else if (n.find("u8string") != std::string::npos || n.find("u8string_view") != std::string::npos ||
                 np.find("char8_t*") != std::string::npos)
            prefix = "u8";
        else if (n.find("u16string") != std::string::npos || n.find("u16string_view") != std::string::npos ||
                 np.find("char16_t*") != std::string::npos)
            prefix = "u";
        else if (n.find("u32string") != std::string::npos || n.find("u32string_view") != std::string::npos ||
                 np.find("char32_t*") != std::string::npos)
            prefix = "U";
        if (raw || is_string_literal(token)) {
            // An unprefixed literal is passed through verbatim; it only gains
            // the encoding prefix the parameter type needs.
            if (*prefix == '\0')
                return std::string(token);
            return prefix + std::string(trim_view(token));
        }
        std::string out;
        out += prefix;
        out.push_back('"');
        out += render::escape_string(token);
        out.push_back('"');
        return out;
    }
    case TypeKind::Char: {
        if (is_char_literal(token))
            return std::string(token);
        if (token.size() == 1) {
            std::string out;
            out += char_literal_prefix(type_name);
            out.push_back(kSingleQuote);
            if (token.front() == kSingleQuote)
                out += "\\'";
            else
                out += render::escape_string(token);
            out.push_back(kSingleQuote);
            return out;
        }
        return std::string(token);
    }
    default: return std::string(token);
    }
}

} // namespace gentest::codegen
