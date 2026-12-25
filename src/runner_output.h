#pragma once

#include "gentest/detail/runtime_context.h"

#include <cstdio>
#include <span>
#include <string>
#include <string_view>

namespace gentest::runner {

class FailureLogScope {
  public:
    explicit FailureLogScope(bool enabled) noexcept;
    FailureLogScope(const FailureLogScope &)            = delete;
    FailureLogScope &operator=(const FailureLogScope &) = delete;
    ~FailureLogScope();

  private:
    bool previous_ = false;
};

// Writes a complete report. Returns false when stdout did not take all of it.
bool write_stdout(std::string_view text) noexcept;

// Hands finished result lines to the system, so a later hang or crash cannot lose them.
class ResultFlushScope {
  public:
    ResultFlushScope()                                    = default;
    ResultFlushScope(const ResultFlushScope &)            = delete;
    ResultFlushScope &operator=(const ResultFlushScope &) = delete;
    ~ResultFlushScope() { (void)std::fflush(stdout); }
};

bool capture_failure_logs() noexcept;
void print_failure_logs(std::span<const std::string> logs);
void print_fixture_failure_logs(const gentest::detail::TestContextInfo &ctx);

} // namespace gentest::runner
