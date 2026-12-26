// Implementation of parsing helpers for gentest attributes

#include "parse.hpp"

#include <algorithm>
#include <cctype>
#include <clang/AST/ASTContext.h>
#include <clang/Basic/LangOptions.h>
#include <clang/Basic/TokenKinds.h>
#include <clang/Lex/Lexer.h>
#include <clang/Lex/PPCallbacks.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Lex/Token.h>
#include <clang/Lex/TokenConcatenation.h>
#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace clang;

namespace gentest::codegen {

namespace {

bool is_identifier_char(char ch) { return std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '_' || ch == '-'; }

std::string_view trim_view(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return text;
}

bool try_start_raw_string(std::string_view text, std::size_t index, std::string &delimiter, std::size_t &open_paren);
bool should_enter_char_literal(std::string_view text, std::size_t index);

std::string to_lower_copy(std::string_view text) {
    std::string lowered(text);
    for (char &ch : lowered) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return lowered;
}

// Names that are reported as mis-scoped when written without the gentest
// namespace. The removed attributes 'fixtures' and 'suite' stay in this list:
// a bare spelling is reported here, and validation reports the removal of the
// gentest-scoped spelling.
bool is_known_gentest_attribute_name(std::string_view name) {
    const std::string lowered = to_lower_copy(name);
    return lowered == "test" || lowered == "bench" || lowered == "benchmark" || lowered == "baseline" || lowered == "jitter" ||
           lowered == "req" || lowered == "requires" || lowered == "skip" || lowered == "template" || lowered == "parameters" ||
           lowered == "items_per_call" || lowered == "ops_per_call" || lowered == "bench_once" || lowered == "bench_warmup" ||
           lowered == "bench_time" || lowered == "range" || lowered == "linspace" || lowered == "geom" || lowered == "geomspace" ||
           lowered == "geospace" || lowered == "logspace" || lowered == "parameter_rows" || lowered == "parameters_pack" ||
           lowered == "fixtures" || lowered == "fast" || lowered == "slow" || lowered == "linux" || lowered == "windows" ||
           lowered == "death" || lowered == "tag" || lowered == "owner" || lowered == "fixture" || lowered == "suite";
}

bool is_gentest_scoped_attribute_token(std::string_view token) {
    token = trim_view(token);
    if (token.empty()) {
        return false;
    }

    std::size_t cursor = 0;
    if (!std::isalpha(static_cast<unsigned char>(token[cursor])) && token[cursor] != '_') {
        return false;
    }
    ++cursor;
    while (cursor < token.size() && is_identifier_char(token[cursor])) {
        ++cursor;
    }
    const std::string_view namespace_name = token.substr(0, cursor);
    while (cursor < token.size() && std::isspace(static_cast<unsigned char>(token[cursor])) != 0) {
        ++cursor;
    }

    return namespace_name == "gentest" && cursor + 1 < token.size() && token[cursor] == ':' && token[cursor + 1] == ':';
}

bool is_known_gentest_unscoped_token(std::string_view token) {
    token = trim_view(token);
    if (token.empty()) {
        return false;
    }

    std::size_t cursor = 0;
    if (!std::isalpha(static_cast<unsigned char>(token[cursor])) && token[cursor] != '_') {
        return false;
    }
    ++cursor;
    while (cursor < token.size() && is_identifier_char(token[cursor])) {
        ++cursor;
    }
    const std::string_view name = token.substr(0, cursor);
    while (cursor < token.size() && std::isspace(static_cast<unsigned char>(token[cursor])) != 0) {
        ++cursor;
    }
    if (cursor + 1 < token.size() && token[cursor] == ':' && token[cursor + 1] == ':') {
        return false;
    }

    return is_known_gentest_attribute_name(name);
}

bool extract_gentest_scoped_payload(std::string_view list, std::string &payload, std::vector<std::string> &mis_scoped_gentest) {
    payload.clear();
    mis_scoped_gentest.clear();

    struct CandidateToken {
        std::string_view token;
    };

    std::vector<CandidateToken> candidates;
    bool                        saw_gentest_scoped = false;

    auto collect_if_gentest_related = [&](std::size_t start, std::size_t end) {
        if (end < start) {
            return;
        }
        const std::string_view token = trim_view(list.substr(start, end - start));
        if (token.empty()) {
            return;
        }
        if (is_gentest_scoped_attribute_token(token)) {
            candidates.push_back(CandidateToken{.token = token});
            saw_gentest_scoped = true;
            return;
        }
        if (is_known_gentest_unscoped_token(token)) {
            mis_scoped_gentest.emplace_back(token);
        }
    };

    auto append_candidate = [&](std::string_view token) {
        if (!payload.empty()) {
            payload += ", ";
        }
        payload.append(token.data(), token.size());
    };

    bool        in_string     = false;
    bool        in_char       = false;
    bool        in_raw_string = false;
    bool        escape        = false;
    int         nesting_depth = 0;
    std::string raw_delimiter;

    std::size_t token_start = 0;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const char ch = list[i];
        if (in_raw_string) {
            if (ch == ')') {
                const std::size_t quote_index = i + raw_delimiter.size() + 1;
                if (quote_index < list.size()) {
                    bool delimiter_matches = true;
                    for (std::size_t j = 0; j < raw_delimiter.size(); ++j) {
                        if (list[i + 1 + j] != raw_delimiter[j]) {
                            delimiter_matches = false;
                            break;
                        }
                    }
                    if (delimiter_matches && list[quote_index] == '"') {
                        in_raw_string = false;
                        i             = quote_index;
                    }
                }
            }
            continue;
        }
        if (in_string) {
            if (escape) {
                escape = false;
            } else if (ch == '\\') {
                escape = true;
            } else if (ch == '"') {
                in_string = false;
            }
            continue;
        }
        if (in_char) {
            if (escape) {
                escape = false;
            } else if (ch == '\\') {
                escape = true;
            } else if (ch == '\'') {
                in_char = false;
            }
            continue;
        }

        std::size_t raw_open_paren = 0;
        if (try_start_raw_string(list, i, raw_delimiter, raw_open_paren)) {
            in_raw_string = true;
            i             = raw_open_paren;
            continue;
        }
        if (ch == '"') {
            in_string = true;
            continue;
        }
        if (ch == '\'' && should_enter_char_literal(list, i)) {
            in_char = true;
            continue;
        }

        if (ch == '(' || ch == '[' || ch == '{') {
            ++nesting_depth;
            continue;
        }
        if (ch == ')' || ch == ']' || ch == '}') {
            if (nesting_depth > 0) {
                --nesting_depth;
            }
            continue;
        }
        if (ch == ',' && nesting_depth == 0) {
            collect_if_gentest_related(token_start, i);
            token_start = i + 1;
        }
    }

    collect_if_gentest_related(token_start, list.size());
    if (!saw_gentest_scoped) {
        return false;
    }

    for (const auto &candidate : candidates) {
        append_candidate(candidate.token);
    }
    return !payload.empty();
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
bool parse_attribute_namespace_and_payload(std::string_view attribute_text, std::string_view &namespace_name, std::string_view &args_text,
                                           std::string &owned_args_text, std::vector<std::string> &mis_scoped_gentest) {
    mis_scoped_gentest.clear();
    std::string_view view = trim_view(attribute_text);
    if (!view.starts_with("[[") || !view.ends_with("]]")) {
        return false;
    }
    view.remove_prefix(2);
    view.remove_suffix(2);
    view                                  = trim_view(view);
    const std::string_view attribute_list = view;

    if (view.starts_with("using")) {
        view.remove_prefix(5);
        view = trim_view(view);

        std::size_t ns_len = 0;
        while (ns_len < view.size() && is_identifier_char(view[ns_len])) {
            ++ns_len;
        }
        if (ns_len == 0) {
            return false;
        }

        namespace_name = view.substr(0, ns_len);
        view.remove_prefix(ns_len);
        view = trim_view(view);
        if (view.empty() || view.front() != ':') {
            return false;
        }

        view.remove_prefix(1);
        args_text = trim_view(view);
        return true;
    }

    std::size_t ns_len = 0;
    while (ns_len < view.size() && is_identifier_char(view[ns_len])) {
        ++ns_len;
    }
    if (ns_len == 0) {
        if (!extract_gentest_scoped_payload(attribute_list, owned_args_text, mis_scoped_gentest)) {
            return false;
        }
        namespace_name = "gentest";
        args_text      = owned_args_text;
        return true;
    }

    namespace_name = view.substr(0, ns_len);
    view.remove_prefix(ns_len);
    view = trim_view(view);
    if (!view.starts_with("::")) {
        if (!extract_gentest_scoped_payload(attribute_list, owned_args_text, mis_scoped_gentest)) {
            return false;
        }
        namespace_name = "gentest";
        args_text      = owned_args_text;
        return true;
    }

    if (namespace_name != "gentest") {
        if (extract_gentest_scoped_payload(attribute_list, owned_args_text, mis_scoped_gentest)) {
            namespace_name = "gentest";
            args_text      = owned_args_text;
            return true;
        }
        return false;
    }

    // For gentest:: lists, normalize mixed tokens so foreign namespaces (or
    // unrelated standard attributes) are ignored regardless of token order,
    // but bare gentest-like tokens still diagnose as mis-scoped.
    if (extract_gentest_scoped_payload(attribute_list, owned_args_text, mis_scoped_gentest)) {
        namespace_name = "gentest";
        args_text      = owned_args_text;
        return true;
    }

    view.remove_prefix(2);
    args_text = trim_view(view);
    return true;
}

bool is_raw_string_delimiter_char(char ch) {
    if (std::isspace(static_cast<unsigned char>(ch)) != 0) {
        return false;
    }
    return ch != '(' && ch != ')' && ch != '\\' && ch != '"';
}

bool is_word_char(char ch) { return std::isalnum(static_cast<unsigned char>(ch)) != 0 || ch == '_'; }

bool is_char_literal_prefix(std::string_view text, std::size_t index) {
    if (index >= 1 && (text[index - 1] == 'L' || text[index - 1] == 'u' || text[index - 1] == 'U')) {
        return index == 1 || !is_word_char(text[index - 2]);
    }
    if (index >= 2 && text[index - 2] == 'u' && text[index - 1] == '8') {
        return index == 2 || !is_word_char(text[index - 3]);
    }
    return false;
}

bool should_enter_char_literal(std::string_view text, std::size_t index) {
    if (index >= text.size() || text[index] != '\'') {
        return false;
    }
    if (is_char_literal_prefix(text, index)) {
        return true;
    }

    const char prev = index > 0 ? text[index - 1] : '\0';
    const char next = index + 1 < text.size() ? text[index + 1] : '\0';
    if (next == '\0') {
        return false;
    }
    // An apostrophe surrounded by preprocessing-number characters is a C++
    // digit separator, not the beginning of a character literal.
    if (std::isalnum(static_cast<unsigned char>(prev)) != 0 && std::isalnum(static_cast<unsigned char>(next)) != 0) {
        return false;
    }
    return true;
}

bool try_start_raw_string(std::string_view text, std::size_t index, std::string &delimiter, std::size_t &open_paren) {
    if (index + 2 >= text.size() || text[index] != 'R' || text[index + 1] != '"') {
        return false;
    }

    std::size_t cursor = index + 2;
    while (cursor < text.size() && text[cursor] != '(') {
        if (!is_raw_string_delimiter_char(text[cursor])) {
            return false;
        }
        ++cursor;
    }
    if (cursor >= text.size()) {
        return false;
    }

    delimiter.assign(text.substr(index + 2, cursor - (index + 2)));
    open_paren = cursor;
    return true;
}

// Join the tokens of source text with one space for each gap, so comments and
// line breaks between them do not become part of the spelling.
std::string normalized_spelling(const std::string &source, const LangOptions &lang_options) {
    std::string out;
    Lexer       lexer(SourceLocation{}, lang_options, source.data(), source.data(), source.data() + source.size());
    Token       token;
    std::size_t previous_end = 0;
    for (;;) {
        lexer.LexFromRawLexer(token);
        if (token.is(tok::eof)) {
            break;
        }
        const auto end   = static_cast<std::size_t>(lexer.getBufferLocation() - source.data());
        const auto begin = end - token.getLength();
        if (!out.empty() && begin != previous_end) {
            out.push_back(' ');
        }
        out.append(source, begin, token.getLength());
        previous_end = end;
    }
    return out;
}

// Undo the given number of macro invocations that passed a token on as part of
// an argument, for example IF_ENABLED([[gentest::test]] void run();).
SourceLocation without_wrappers(SourceLocation location, unsigned wrappers, const SourceManager &sm) {
    for (; wrappers > 0 && sm.isMacroArgExpansion(location); --wrappers) {
        location = sm.getImmediateSpellingLoc(location);
    }
    return location;
}

unsigned count_wrappers(SourceLocation location, const SourceManager &sm) {
    unsigned wrappers = 0;
    for (; sm.isMacroArgExpansion(location); location = sm.getImmediateSpellingLoc(location)) {
        ++wrappers;
    }
    return wrappers;
}

bool is_written_in_file(SourceLocation location, const SourceManager &sm) {
    return without_wrappers(location, count_wrappers(location, sm), sm).isFileID();
}

// Rebuild the text of an attribute list, keeping the spelling inside literals.
// Arguments written in a file keep the names of macros they use, because the
// values of parameters appear in case names. A list that comes from a macro
// has only its expansion: the names in it mean nothing outside the macro body.
std::string spell_attribute_list(std::span<const Token> list, const Preprocessor &pp) {
    const auto              &sm           = pp.getSourceManager();
    const auto              &lang_options = pp.getLangOpts();
    const TokenConcatenation spacing(pp);

    std::string    text;
    const bool     written_in_file = is_written_in_file(list.front().getLocation(), sm);
    const unsigned wrappers        = count_wrappers(list.front().getLocation(), sm);
    std::size_t    argument_depth  = 0;
    // The last macro that stands for whole attributes, not for an argument.
    SourceLocation expanded;
    for (std::size_t index = 0; index < list.size();) {
        const Token &token = list[index];
        // The brackets of "[[" and "]]" may be separate in the source.
        // Expansion can put two distinct tokens together, as in -value with value = -1.
        if (index > 1 && index + 1 < list.size() &&
            (token.hasLeadingSpace() || token.isAtStartOfLine() || spacing.AvoidConcat(list[index - 2], list[index - 1], token))) {
            text.push_back(' ');
        }

        const SourceLocation location = without_wrappers(token.getLocation(), wrappers, sm);
        if (written_in_file && location.isMacroID()) {
            const SourceLocation invocation = sm.getExpansionLoc(location);
            if (argument_depth == 0) {
                expanded = invocation;
            }
            if (invocation != expanded) {
                text += normalized_spelling(Lexer::getSourceText(sm.getExpansionRange(location), sm, lang_options).str(), lang_options);
                const auto from_invocation = [&](const Token &other) {
                    const SourceLocation origin = without_wrappers(other.getLocation(), wrappers, sm);
                    return origin.isMacroID() && sm.getExpansionLoc(origin) == invocation;
                };
                while (index < list.size() && from_invocation(list[index])) {
                    ++index;
                }
                continue;
            }
        }

        if (token.is(tok::l_paren)) {
            ++argument_depth;
        } else if (token.is(tok::r_paren) && argument_depth > 0) {
            --argument_depth;
        }

        // The brackets around the list can be digraphs.
        if (index < 2 || index + 2 >= list.size()) {
            text += token.is(tok::l_square) ? "[" : "]";
        } else {
            text += Lexer::getSpelling(token, sm, lang_options);
        }
        ++index;
    }
    return text;
}

// Position of the bracket that opens the group closed at tokens[close].
std::optional<std::size_t> find_group_open(std::span<const Token> tokens, std::size_t close, tok::TokenKind open_kind) {
    const tok::TokenKind close_kind = tokens[close].getKind();
    std::size_t          depth      = 0;
    for (std::size_t index = close + 1; index > 0; --index) {
        const Token &token = tokens[index - 1];
        if (token.is(close_kind)) {
            ++depth;
        } else if (token.is(open_kind) && --depth == 0) {
            return index - 1;
        }
    }
    return std::nullopt;
}

enum class DeclarationKind { Function, Scope };

// Step backward over the specifiers written between an attribute list and the
// token Clang reports for the declaration: names and keywords (inline, static,
// virtual, const, ...) and parenthesized specifier arguments such as
// explicit(...), alignas(...) or __attribute__((...)). Attributes in front of
// the keyword of a class or namespace belong to a different declaration.
std::size_t skip_specifiers_backward(std::span<const Token> tokens, std::size_t cursor, DeclarationKind kind) {
    while (cursor > 0) {
        const Token &previous = tokens[cursor - 1];
        if (kind == DeclarationKind::Scope &&
            previous.isOneOf(tok::kw_struct, tok::kw_class, tok::kw_union, tok::kw_enum, tok::kw_namespace)) {
            break;
        }
        if (previous.getIdentifierInfo() != nullptr) {
            --cursor;
            continue;
        }
        if (previous.isNot(tok::r_paren)) {
            break;
        }
        const auto open = find_group_open(tokens, cursor - 1, tok::l_paren);
        if (!open || *open == 0 || tokens[*open - 1].getIdentifierInfo() == nullptr) {
            break;
        }
        cursor = *open - 1;
    }
    return cursor;
}

// Collect the attribute lists that precede tokens[cursor].
void scan_attributes_before(AttributeCollection &collected, std::span<const Token> tokens, std::size_t cursor, DeclarationKind kind,
                            const Preprocessor &pp) {
    for (;;) {
        cursor = skip_specifiers_backward(tokens, cursor, kind);
        if (cursor < 4 || tokens[cursor - 1].isNot(tok::r_square) || tokens[cursor - 2].isNot(tok::r_square)) {
            break;
        }

        // Match the closing "]]" against its opening "[[", allowing nested
        // subscripts inside attribute arguments.
        const auto open = find_group_open(tokens, cursor - 1, tok::l_square);
        if (!open || tokens[*open + 1].isNot(tok::l_square)) {
            break;
        }
        const auto        list           = tokens.subspan(*open, cursor - *open);
        const std::string attribute_text = spell_attribute_list(list, pp);
        cursor                           = *open;

        std::string_view         namespace_name;
        std::string_view         args_text;
        std::string              owned_args_text;
        std::vector<std::string> mis_scoped_gentest;
        const bool               parsed_list =
            parse_attribute_namespace_and_payload(attribute_text, namespace_name, args_text, owned_args_text, mis_scoped_gentest);
        collected.mis_scoped_gentest.insert(collected.mis_scoped_gentest.end(), mis_scoped_gentest.begin(), mis_scoped_gentest.end());
        if (!parsed_list) {
            continue;
        }

        if (namespace_name != "gentest") {
            // Attributes that a macro adds are not written on this declaration.
            if (is_written_in_file(list.front().getLocation(), pp.getSourceManager())) {
                collected.other_namespaces.push_back(attribute_text);
            }
            continue;
        }

        auto parsed = parse_attribute_list(args_text);
        collected.gentest.insert(collected.gentest.begin(), parsed.begin(), parsed.end());
    }
}

} // namespace

// Records tokens only while the preprocessor reads files this target owns.
class AttributeTokens::FileFilter final : public PPCallbacks {
  public:
    FileFilter(AttributeTokens &tokens, const SourceManager &sm) : tokens_(tokens), sm_(sm) {}

    void FileChanged(SourceLocation location, FileChangeReason, SrcMgr::CharacteristicKind kind, FileID) override {
        tokens_.recording_ = !SrcMgr::isSystem(kind) || tokens_.listed_inputs_.contains(sm_, location);
    }

  private:
    AttributeTokens     &tokens_;
    const SourceManager &sm_;
};

void AttributeTokens::attach(Preprocessor &preprocessor) {
    preprocessor_ = &preprocessor;
    tokens_.clear();
    by_location_.clear();
    recording_ = true;
    preprocessor.addPPCallbacks(std::make_unique<FileFilter>(*this, preprocessor.getSourceManager()));
    preprocessor.setTokenWatcher([this](const Token &token) {
        if (recording_ && !token.isAnnotation()) {
            tokens_.push_back(token);
        }
    });
}

std::optional<std::size_t> AttributeTokens::find(SourceLocation location) const {
    if (location.isInvalid()) {
        return std::nullopt;
    }
    if (by_location_.size() != tokens_.size()) {
        by_location_.clear();
        by_location_.reserve(tokens_.size());
        for (std::size_t index = 0; index < tokens_.size(); ++index) {
            by_location_.emplace_back(tokens_[index].getLocation().getRawEncoding(), index);
        }
        std::ranges::sort(by_location_);
    }
    const auto it = std::ranges::lower_bound(by_location_, std::pair{location.getRawEncoding(), std::size_t{0}});
    if (it == by_location_.end() || it->first != location.getRawEncoding()) {
        return std::nullopt;
    }
    return it->second;
}

auto collect_gentest_attributes_for(const FunctionDecl &func, const AttributeTokens &tokens) -> AttributeCollection {
    AttributeCollection collected;

    // Clang reports the start of a member declaration at its leading
    // attribute list, but the start of a free function after it. Start members
    // at their declared type instead; the token scan then steps back over any
    // specifiers (inline, static, virtual, const, ...) written between the
    // attributes and that location.
    SourceLocation begin;

    if (auto *method = llvm::dyn_cast<CXXMethodDecl>(&func)) {
        if (auto *tsi = method->getTypeSourceInfo()) {
            begin = tsi->getTypeLoc().getBeginLoc();
        }
        if (!begin.isValid()) {
            begin = func.getLocation();
        }
    } else {
        begin = func.getBeginLoc();
    }

    if (const auto position = tokens.find(begin)) {
        scan_attributes_before(collected, tokens.tokens(), *position, DeclarationKind::Function, tokens.preprocessor());
    }
    return collected;
}

auto collect_gentest_attributes_for(const CXXRecordDecl &rec, const AttributeTokens &tokens) -> AttributeCollection {
    const auto collect = [&](const CXXRecordDecl &decl) {
        AttributeCollection collected;
        const auto          qualifier = decl.getQualifierLoc();
        if (const auto position = tokens.find(qualifier ? qualifier.getBeginLoc() : decl.getLocation())) {
            scan_attributes_before(collected, tokens.tokens(), *position, DeclarationKind::Scope, tokens.preprocessor());
        }
        return collected;
    };

    // Attributes on a forward declaration apply to the class as well. Repeating
    // them is fine; validation reports two different lifetimes as a duplicate.
    AttributeCollection collected = collect(rec);
    for (const auto *redeclaration : rec.redecls()) {
        const auto *other = llvm::dyn_cast<CXXRecordDecl>(redeclaration);
        if (other == nullptr || other == &rec) {
            continue;
        }
        auto more = collect(*other);
        for (auto &attribute : more.gentest) {
            const auto same = [&](const ParsedAttribute &known) {
                return known.name == attribute.name && known.arguments == attribute.arguments;
            };
            if (std::ranges::none_of(collected.gentest, same)) {
                collected.gentest.push_back(std::move(attribute));
            }
        }
        collected.mis_scoped_gentest.insert(collected.mis_scoped_gentest.end(), more.mis_scoped_gentest.begin(),
                                            more.mis_scoped_gentest.end());
    }
    return collected;
}

auto collect_gentest_attributes_for(const NamespaceDecl &ns, const AttributeTokens &tokens) -> AttributeCollection {
    AttributeCollection collected;
    if (const auto position = tokens.find(ns.getLocation())) {
        scan_attributes_before(collected, tokens.tokens(), *position, DeclarationKind::Scope, tokens.preprocessor());
    }
    return collected;
}

} // namespace gentest::codegen
