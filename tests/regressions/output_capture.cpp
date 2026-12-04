#include "output_capture.hpp"

// The target compiler supplies the native headers and intrinsics for the
// helper used by these cases.
#ifndef GENTEST_CODEGEN

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

void output_capture::writeNativeStdout(std::string_view text) {
#ifdef _WIN32
    DWORD written = 0;
    gentest::require(::WriteFile(::GetStdHandle(STD_OUTPUT_HANDLE), text.data(), static_cast<DWORD>(text.size()), &written, nullptr) != 0);
    gentest::expect_eq(written, text.size());
#else
    gentest::expect_eq(::write(STDOUT_FILENO, text.data(), text.size()), static_cast<ssize_t>(text.size()));
#endif
}

#endif
