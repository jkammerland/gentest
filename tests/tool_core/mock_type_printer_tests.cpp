#include "mock_default_argument.hpp"
#include "mock_type_printer.hpp"

#include <clang/AST/Decl.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

// The compiler declares va_list as a class, an array of one or a plain
// pointer, depending on the target.
int check_va_list(const std::string &target, const std::vector<std::string> &expected) {
    const auto ast = clang::tooling::buildASTFromCodeWithArgs(R"cpp(
        using va_list = __builtin_va_list;
        template <class T> struct Box {};
        void format(va_list, const va_list, va_list &, const va_list &, va_list *, void (*)(va_list), Box<va_list>);
    )cpp",
                                                              {"-std=c++20", "--target=" + target, "-Wno-everything"});
    if (!ast || ast->getDiagnostics().hasErrorOccurred()) {
        std::cerr << "FAIL: cannot parse va_list fixture for " << target << '\n';
        return 1;
    }

    const clang::FunctionDecl *function = nullptr;
    for (const auto *decl : ast->getASTContext().getTranslationUnitDecl()->decls()) {
        if (const auto *candidate = llvm::dyn_cast<clang::FunctionDecl>(decl); candidate && candidate->getName() == "format") {
            function = candidate;
        }
    }
    if (function == nullptr || function->getNumParams() != expected.size()) {
        std::cerr << "FAIL: missing va_list parameters for " << target << "\n";
        return 1;
    }

    int failures = 0;
    for (unsigned i = 0; i < function->getNumParams(); ++i) {
        const auto type = function->getParamDecl(i)->getType();
        const auto text =
            gentest::codegen::print_mock_type(type, ast->getASTContext(), gentest::codegen::MockTypeSpelling::Canonical, "value");
        if (text != expected[i]) {
            std::cerr << "FAIL: " << target << " va_list parameter " << i << ": " << text << '\n';
            ++failures;
        }
    }
    return failures;
}

// MSVC cannot parse a qualified literal operator inside a class.
int check_literal_operators(const std::string &target, const std::vector<std::string> &expected) {
    const auto ast = clang::tooling::buildASTFromCodeWithArgs(R"cpp(
        namespace app {
        int operator""_bytes(unsigned long long);
        int operator""_text(const char *, decltype(sizeof(0)));
        template <char... Digits> int operator""_digits();
        }
        using namespace app;
        void method(int bytes = 5_bytes, int text = "a"_text, int digits = 12_digits);
    )cpp",
                                                              {"-std=c++20", "--target=" + target});
    if (!ast || ast->getDiagnostics().hasErrorOccurred()) {
        std::cerr << "FAIL: cannot parse literal operators for " << target << '\n';
        return 1;
    }

    const clang::FunctionDecl *method = nullptr;
    for (const auto *decl : ast->getASTContext().getTranslationUnitDecl()->decls()) {
        if (const auto *candidate = llvm::dyn_cast<clang::FunctionDecl>(decl); candidate && candidate->getName() == "method") {
            method = candidate;
        }
    }
    if (method == nullptr || method->getNumParams() != expected.size()) {
        std::cerr << "FAIL: missing literal operator parameters for " << target << '\n';
        return 1;
    }

    int failures = 0;
    for (unsigned i = 0; i < method->getNumParams(); ++i) {
        const auto text = gentest::codegen::print_mock_default_argument(*method->getParamDecl(i), ast->getASTContext(), true, nullptr);
        if (text != expected[i]) {
            std::cerr << "FAIL: " << target << " literal operator " << i << ": " << text.value_or("(none)") << '\n';
            ++failures;
        }
    }
    return failures;
}

// A C constant such as `((HANDLE)-1)` has the width of a pointer.
int check_pointer_constant(const std::string &target, std::string_view expected) {
    const auto ast = clang::tooling::buildASTFromCodeWithArgs(R"cpp(
        #define NO_HANDLE ((Handle)-1)
        struct Device {
            using Handle = void *;
            void method(Handle handle = NO_HANDLE);
        };
    )cpp",
                                                              {"-std=c++20", "--target=" + target});
    if (!ast || ast->getDiagnostics().hasErrorOccurred()) {
        std::cerr << "FAIL: cannot parse a pointer constant for " << target << '\n';
        return 1;
    }

    const clang::FunctionDecl *method = nullptr;
    for (const auto *decl : ast->getASTContext().getTranslationUnitDecl()->decls()) {
        if (const auto *record = llvm::dyn_cast<clang::CXXRecordDecl>(decl); record && record->getName() == "Device") {
            method = *record->method_begin();
        }
    }
    if (method == nullptr || method->getNumParams() != 1) {
        std::cerr << "FAIL: missing pointer constant for " << target << '\n';
        return 1;
    }

    // Only a mock that derives from the target can keep the macro.
    int failures = 0;
    for (const bool derives : {true, false}) {
        const auto text = gentest::codegen::print_mock_default_argument(*method->getParamDecl(0), ast->getASTContext(), derives, nullptr);
        if (text != (derives ? "NO_HANDLE" : expected)) {
            std::cerr << "FAIL: " << target << " pointer constant: " << text.value_or("(none)") << '\n';
            ++failures;
        }
    }
    return failures;
}

// Every parameter has a default argument. The mock names it from namespace
// gentest, or has none when the expected text is empty.
int check_default_arguments() {
    const auto ast = clang::tooling::buildASTFromCodeWithArgs(R"cpp(
        #define IDENTITY(value) (value)
        #define SUM (kOne + 1)
        #define GLOBAL_CALL app::twice(2)
        #define CALL twice(2)
        #define MAKE Box<int>{2}
        #define HANDLER ((Handler)1)
        #define NO_POINTER ((app::Pointer)-1)
        #define ALIASED shortcut::kUsed + 1
        #define USED kUsed + 1
        #define SLOT ::detail::Slot{3}
        #define HIDDEN_SLOT detail::Slot{3}
        #define NAMED(value) Named{value, #value}
        typedef void (*Handler)(int);
        struct Named { int value; const char *text; };
        namespace detail { struct Slot { int index; }; }
        namespace gentest { namespace detail {} }
        namespace app { constexpr int kUsed = 1; }
        namespace shortcut = app;
        using app::kUsed;
        namespace app {
        enum class Color { Red, Blue };
        enum Plain { First };
        template <class T, int N = 1> struct Box { T value; static int make(); };
        struct Size { unsigned long long value; };
        Size operator""_bytes(unsigned long long);
        Size operator""_text(const char *, decltype(sizeof(0)));
        template <char... Digits> int operator""_digits();
        Color operator|(Color, Color);
        using Pointer = int *;
        using Unsigned = unsigned long;
        using Constant = const Color;
        namespace inner { int value; }
        inline namespace v1 { extern int versioned; }
        constexpr int kOne = 1;
        constexpr int twice(int value) { return value * 2; }
        int runtime();
        template <class T> concept Small = sizeof(T) < 4;
        class Service {
            static constexpr int kPrivate = -3;
            static constexpr double kHalf = 0.5;
            static int hidden();
            struct Secret {};
          protected:
            static int visible();
            int field;
          public:
            static constexpr int kPublic = 5;
            void method(Color p00 = Color::Red, Plain p01 = First, int p02 = inner::value, int p03 = versioned,
                        int p04 = Box<Color>::make(), Color p05 = static_cast<Color>(1), Color p06 = (Color)1, Color p07 = Color{},
                        int p08 = sizeof(Color[2]), Pointer p09 = Pointer(), Unsigned p10 = Unsigned(1), Pointer p11 = (Pointer)0,
                        const Color &p12 = static_cast<const Constant &>(Color::Red), Color p13 = Color::Red | Color::Blue,
                        int p14 = IDENTITY(kOne), int p15 = SUM, int p16 = GLOBAL_CALL, int p17 = CALL, Box<int> p18 = MAKE,
                        Size p19 = 5_bytes, Size p20 = "a\"b"_text, int p21 = 12_digits, int p22 = kPrivate, int p23 = kPrivate + runtime(),
                        double p24 = kHalf, const int *p25 = &kPrivate, int p26 = hidden(), int p27 = sizeof(Secret), int p28 = visible(),
                        int p29 = __builtin_ffs(4), int p30 = [](Color color) { int local = kOne; return local; }(Color::Red),
                        Handler p31 = HANDLER, Pointer p32 = NO_POINTER, detail::Slot p33 = SLOT, detail::Slot p34 = HIDDEN_SLOT,
                        Named p35 = NAMED(kOne), Named p36 = NAMED(kPublic), Named p37 = NAMED(4), int Service::*p38 = &Service::field,
                        int p39 = ALIASED, int p40 = USED,
                        bool p41 = Small<Color>, bool p42 = requires(Color color) { { color } -> Small; },
                        int p43 = [](Small auto... values) { return kOne; }('a'));
        };
        } // namespace app
    )cpp",
                                                              {"-std=c++20", "--target=x86_64-unknown-linux-gnu", "-Wno-everything"});
    if (!ast || ast->getDiagnostics().hasErrorOccurred()) {
        std::cerr << "FAIL: cannot parse default argument fixture\n";
        return 1;
    }

    const clang::FunctionDecl *method = nullptr;
    for (const auto *decl : ast->getASTContext().getTranslationUnitDecl()->decls()) {
        const auto *scope = llvm::dyn_cast<clang::NamespaceDecl>(decl);
        if (scope == nullptr) {
            continue;
        }
        for (const auto *member : scope->decls()) {
            const auto *record = llvm::dyn_cast<clang::CXXRecordDecl>(member);
            if (record == nullptr || record->getName() != "Service") {
                continue;
            }
            for (const auto *candidate : record->methods()) {
                if (candidate->getName() == "method") {
                    method = candidate;
                }
            }
        }
    }

    const std::vector<std::optional<std::string>> expected = {
        "::app::Color::Red",
        "::app::First",
        "::app::inner::value",
        "::app::versioned",
        "::app::Box<::app::Color>::make()",
        "static_cast<::app::Color>(1)",
        "(::app::Color)1",
        "::app::Color{}",
        "sizeof(::app::Color[2])",
        "::std::type_identity_t<int *>()",
        "::std::type_identity_t<unsigned long>(1)",
        "(::std::type_identity_t<int *>)0",
        "static_cast<const ::std::type_identity_t<const ::app::Color> &>(::app::Color::Red)",
        "::app::Color::Red | ::app::Color::Blue",
        "IDENTITY(::app::kOne)",
        "2",
        "GLOBAL_CALL",
        "4",
        std::nullopt,
        R"(::app::operator""_bytes(5ULL))",
        R"(::app::operator""_text("a\"b", 3UL))",
        R"(::app::operator""_digits<'1', '2'>())",
        "static_cast<int>(-3LL)",
        "static_cast<int>(-3LL) + ::app::runtime()",
        "static_cast<double>(0x1p-1)",
        std::nullopt,
        std::nullopt,
        "1",
        "::app::Service::visible()",
        "__builtin_ffs(4)",
        "[](::app::Color color) { int local = ::app::kOne; return local; }(::app::Color::Red)",
        "HANDLER",
        "NO_POINTER",
        "SLOT",
        std::nullopt,
        std::nullopt,
        "NAMED(kPublic)",
        "NAMED(4)",
        std::nullopt,
        "ALIASED",
        "USED",
        "::app::Small<::app::Color>",
        "false",
        "[](::app::Small auto... values) { return ::app::kOne; }('a')",
    };
    if (method == nullptr || method->getNumParams() != expected.size()) {
        std::cerr << "FAIL: missing parameters with default arguments\n";
        return 1;
    }

    // Only a mock that derives from Service can call a protected function, or
    // find a member that a macro does not qualify.
    constexpr unsigned kProtected = 28;
    constexpr unsigned kMember    = 36;
    int                failures   = 0;
    for (unsigned i = 0; i < method->getNumParams(); ++i) {
        for (const bool derives : {true, false}) {
            const auto text =
                gentest::codegen::print_mock_default_argument(*method->getParamDecl(i), ast->getASTContext(), derives, nullptr);
            const auto want = (i == kProtected || i == kMember) && !derives ? std::nullopt : expected[i];
            if (text != want) {
                std::cerr << "FAIL: default argument " << i << ": " << text.value_or("(none)") << '\n';
                ++failures;
            }
        }
    }
    return failures;
}

// Each parameter of the function has a type with one template argument value.
int check_template_argument_values() {
    const auto ast = clang::tooling::buildASTFromCodeWithArgs(R"cpp(
        namespace detail {
        enum class Mode { Fast, Slow };
        struct Point { int x; int y; };
        struct Marker : Point { Mode mode; char tag[2]; float weight; const int *slot; };
        union Either { int number; double real; };
        struct Text { char text[8]; };
        struct Wide { long long big; unsigned small; bool flag; void *none; int Point::*axis; };
        struct Outer { struct { int inner; } nested; };
        int slots[3];
        Marker marker;
        } // namespace detail
        template <auto Value> struct Box {};
        template <int &Reference> struct Alias {};
        template <detail::Point *Pointer> struct Base {};
        void values(Box<detail::Point{1, -2}>, Box<detail::Marker{{1, 2}, detail::Mode::Slow, {'a', 'b'}, 1.5f, &detail::slots[2]}>,
                    Box<detail::Either{.real = 0.5}>, Box<detail::Text{"a\"\\\n1"}>, Box<detail::Wide{5000000000, 7u, true, nullptr, &detail::Point::y}>, Box<detail::Outer{{3}}>,
                    Box<&detail::slots[1]>, Box<&detail::marker.weight>, Box<detail::slots + 3>, Alias<detail::marker.y>,
                    Base<static_cast<detail::Point *>(&detail::marker)>, Box<0.1>, Box<-0.0f>, Box<static_cast<detail::Mode>(7)>);
    )cpp",
                                                              {"-std=c++20", "--target=x86_64-unknown-linux-gnu", "-Wno-everything"});
    if (!ast || ast->getDiagnostics().hasErrorOccurred()) {
        std::cerr << "FAIL: cannot parse template argument fixture\n";
        return 1;
    }

    const std::vector<std::string> expected{
        "::Box<::detail::Point{1, -2}>",
        "::Box<::detail::Marker{::detail::Point{1, 2}, ::detail::Mode::Slow, {97, 98}, 0x1.8p0F, &::detail::slots[2]}>",
        "::Box<::detail::Either{.real = 0x1p-1}>",
        R"(::Box<::detail::Text{"a\042\134\0121\000\000"}>)",
        "::Box<::detail::Wide{5000000000LL, 7, true, nullptr, &::detail::Point::y}>",
        "::Box<::detail::Outer{{3}}>",
        "::Box<&::detail::slots[1]>",
        "::Box<&::detail::marker.weight>",
        "::Box<::detail::slots + 3>",
        "::Alias<static_cast<::detail::Point &>(::detail::marker).y>",
        "::Base<&static_cast<::detail::Point &>(::detail::marker)>",
        "::Box<0x1.999999999999ap-4>",
        "::Box<-0x0p0F>",
        "::Box<static_cast<::detail::Mode>(7)>",
    };
    const clang::FunctionDecl *function = nullptr;
    for (const auto *decl : ast->getASTContext().getTranslationUnitDecl()->decls()) {
        if (const auto *candidate = llvm::dyn_cast<clang::FunctionDecl>(decl); candidate && candidate->getName() == "values") {
            function = candidate;
        }
    }
    if (function == nullptr || function->getNumParams() != expected.size()) {
        std::cerr << "FAIL: missing template argument parameters\n";
        return 1;
    }

    int failures = 0;
    for (unsigned i = 0; i < function->getNumParams(); ++i) {
        const auto text = gentest::codegen::print_mock_type(function->getParamDecl(i)->getType(), ast->getASTContext(),
                                                            gentest::codegen::MockTypeSpelling::Canonical);
        if (text != expected[i]) {
            std::cerr << "FAIL: template argument " << i << ": " << text << '\n';
            ++failures;
        }
    }
    return failures;
}

// A mock may use a private type only through a public alias template or a
// typedef that it replaces, and a protected one only when it derives from the
// target.
int check_nameable_types() {
    const auto ast = clang::tooling::buildASTFromCodeWithArgs(R"cpp(
        template <class T> struct Box {};
        class Service {
            struct Secret { struct Inner {}; };
            using Number = int;
          protected:
            struct Shared {};
          public:
            struct Open {};
            void method(Open, Number, Secret *, Box<Secret>, void (*)(const Secret &), int Secret::*, Secret::Inner, Shared &, Box<Shared[2]>);
        };
    )cpp",
                                                              {"-std=c++20", "-Wno-everything"});
    if (!ast || ast->getDiagnostics().hasErrorOccurred()) {
        std::cerr << "FAIL: cannot parse private type fixture\n";
        return 1;
    }

    const clang::CXXMethodDecl *method = nullptr;
    for (const auto *decl : ast->getASTContext().getTranslationUnitDecl()->decls()) {
        const auto *record = llvm::dyn_cast<clang::CXXRecordDecl>(decl);
        for (const auto *candidate : record != nullptr ? record->methods() : clang::CXXRecordDecl::method_range{{}, {}}) {
            if (candidate->getIdentifier() != nullptr && candidate->getName() == "method") {
                method = candidate;
            }
        }
    }
    const std::string public_types    = "yynnnnnnn";
    const std::string protected_types = "yynnnnnyy";
    if (method == nullptr || method->getNumParams() != public_types.size()) {
        std::cerr << "FAIL: missing parameters with private types\n";
        return 1;
    }

    int failures = 0;
    for (const bool derives : {false, true}) {
        std::string nameable;
        for (const auto *param : method->parameters()) {
            nameable += gentest::codegen::can_print_mock_type(param->getType(), ast->getASTContext(),
                                                              gentest::codegen::MockTypeSpelling::Canonical, derives)
                            ? 'y'
                            : 'n';
        }
        if (nameable != (derives ? protected_types : public_types)) {
            std::cerr << "FAIL: nameable types (derives: " << derives << "): " << nameable << '\n';
            ++failures;
        }
    }
    return failures;
}

} // namespace

int main() {
    // Keep the input independent of system headers and valid for every host ABI.
    const auto ast = clang::tooling::buildASTFromCodeWithArgs(R"cpp(
        namespace detail { struct Handle { int id; }; }
        template <class T> struct Box {};
        void pointers(int detail::Handle::*, int detail::Handle::* const,
                      int (detail::Handle::*)(double) const,
                      Box<int detail::Handle::*>);
    )cpp",
                                                              {"-std=c++20"});
    if (!ast || ast->getDiagnostics().hasErrorOccurred()) {
        std::cerr << "FAIL: cannot parse member pointer fixture\n";
        return 1;
    }

    const clang::FunctionDecl *function = nullptr;
    for (const auto *decl : ast->getASTContext().getTranslationUnitDecl()->decls()) {
        if (const auto *candidate = llvm::dyn_cast<clang::FunctionDecl>(decl); candidate && candidate->getName() == "pointers") {
            function = candidate;
        }
    }
    if (!function || function->getNumParams() != 4) {
        std::cerr << "FAIL: missing member pointer parameters\n";
        return 1;
    }

    // Exact spellings guard MSVC's parsing ambiguity; named and abstract
    // declarators must both retain qualification and member/function qualifiers.
    const std::string expected[] = {"int (::detail::Handle::*)", "int (::detail::Handle::*const)",
                                    "int (::detail::Handle::*)(double) const", "::Box<int (::detail::Handle::*)>"};
    const std::string named[]    = {"int (::detail::Handle::*value)", "int (::detail::Handle::*const value)",
                                    "int (::detail::Handle::*value)(double) const", "::Box<int (::detail::Handle::*)> value"};
    int               failures   = 0;
    for (unsigned i = 0; i < function->getNumParams(); ++i) {
        for (const auto spelling : {gentest::codegen::MockTypeSpelling::Canonical, gentest::codegen::MockTypeSpelling::AsWritten}) {
            const auto type       = function->getParamDecl(i)->getType();
            const auto abstract   = gentest::codegen::print_mock_type(type, ast->getASTContext(), spelling);
            const auto declarator = gentest::codegen::print_mock_type(type, ast->getASTContext(), spelling, "value");
            if (abstract != expected[i] || declarator != named[i]) {
                std::cerr << "FAIL: parameter " << i << ": " << abstract << " / " << declarator << '\n';
                ++failures;
            }
        }
    }

    failures +=
        check_va_list("x86_64-unknown-linux-gnu", {"::std::decay_t<::std::va_list> value", "::std::decay_t<const ::std::va_list> value",
                                                   "::std::va_list (&value)", "const ::std::va_list (&value)", "::std::va_list (*value)",
                                                   "void (*value)(::std::decay_t<::std::va_list>)", "::Box<::std::va_list> value"});
    failures += check_va_list("aarch64-unknown-linux-gnu",
                              {"::std::va_list value", "const ::std::va_list value", "::std::va_list &value", "const ::std::va_list &value",
                               "::std::va_list *value", "void (*value)(::std::va_list)", "::Box<::std::va_list> value"});
    failures += check_va_list("arm64-apple-macosx14", {"char *value", "char *const value", "char *&value", "char *const &value",
                                                       "char **value", "void (*value)(char *)", "::Box<char *> value"});
    failures +=
        check_pointer_constant("x86_64-unknown-linux-gnu", "reinterpret_cast<::std::type_identity_t<void *>>(18446744073709551615ULL)");
    failures +=
        check_pointer_constant("x86_64-pc-windows-msvc", "reinterpret_cast<::std::type_identity_t<void *>>(18446744073709551615ULL)");
    failures += check_pointer_constant("i686-pc-windows-msvc", "reinterpret_cast<::std::type_identity_t<void *>>(4294967295U)");
    failures +=
        check_literal_operators("x86_64-unknown-linux-gnu", {R"(::app::operator""_bytes(5ULL))", R"(::app::operator""_text("a", 1UL))",
                                                             R"(::app::operator""_digits<'1', '2'>())"});
    failures +=
        check_literal_operators("x86_64-pc-windows-msvc",
                                {R"([]() -> decltype(auto) { using ::app::operator""_bytes; return operator""_bytes(5ULL); }())",
                                 R"([]() -> decltype(auto) { using ::app::operator""_text; return operator""_text("a", 1ULL); }())",
                                 R"([]() -> decltype(auto) { using ::app::operator""_digits; return operator""_digits<'1', '2'>(); }())"});
    failures += check_default_arguments();
    failures += check_template_argument_values();
    failures += check_nameable_types();
    return failures == 0 ? 0 : 1;
}
