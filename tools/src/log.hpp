// Thread-safe stderr logging for gentest_codegen.
#pragma once

#include <fmt/format.h>
#include <llvm/Support/raw_ostream.h>
#include <mutex>
#include <string_view>
#include <utility>

namespace gentest::codegen {

// Discovery snapshots must not hide warnings on a later build.
inline thread_local unsigned diagnostic_count = 0;

inline std::mutex &errs_mutex() {
    static std::mutex mu;
    return mu;
}

template <typename... Args> void log_err(fmt::format_string<Args...> format_string, Args &&...args) {
    ++diagnostic_count;
    std::lock_guard<std::mutex> lock(errs_mutex());
    fmt::memory_buffer          buffer;
    buffer.reserve(256);
    fmt::format_to(std::back_inserter(buffer), format_string, std::forward<Args>(args)...);
    llvm::errs().write(buffer.data(), buffer.size());
}

inline void log_err_raw(std::string_view message) {
    ++diagnostic_count;
    std::lock_guard<std::mutex> lock(errs_mutex());
    llvm::errs() << message;
}

} // namespace gentest::codegen
