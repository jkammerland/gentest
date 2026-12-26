// Core attribute list parsing API with no Clang dependencies.
//
// parse_attribute_list: parse a comma-separated list inside
//   [[using gentest: ...]] into ParsedAttribute items.
//
// Returns: a vector of ParsedAttribute with attribute names and argument
// strings (raw, unescaped) in order of appearance. Unknown syntax segments are
// ignored; higher layers validate.
#pragma once

#include "model.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gentest::codegen {

struct ExpressionList {
    std::vector<std::string> items;
    // Two commas had nothing between them, or the text ended with a comma.
    bool had_empty_item = false;
};

// Split C++ expressions at top-level commas, retaining literal spelling and nested expressions.
auto split_expressions(std::string_view expressions) -> ExpressionList;
auto split_expression_list(std::string_view expressions) -> std::vector<std::string>;

struct StringValue {
    std::string value;
    // Whether every escape was decoded. An escape that is not valid in a narrow
    // literal keeps its backslash.
    bool supported_escapes = true;
};

// Read text that consists of unprefixed "..." and R"(...)" literals only, and
// join adjacent ones as the compiler does. Any other text has no value.
auto parse_string_literal(std::string_view text) -> std::optional<StringValue>;

// The value of a string literal, or other text trimmed and otherwise unchanged.
auto decode_string_literal(std::string_view value) -> std::string;

// Parse comma-separated attribute list into parsed attributes.
auto parse_attribute_list(std::string_view list) -> std::vector<ParsedAttribute>;

} // namespace gentest::codegen
