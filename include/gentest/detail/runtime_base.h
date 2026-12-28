#pragma once

#include "gentest/detail/runtime_config.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace gentest {

class failure : public std::runtime_error {
  public:
    explicit failure(const std::string &message) : std::runtime_error(message) {}
};

// Fatal assertion exception that is NOT derived from std::exception.
// This is intentionally separate from `failure` so we fully control the
// exception boundary. Destructors still run during stack unwinding.
class assertion {
  public:
    explicit assertion(std::string message) : msg_(std::move(message)) {}
    const std::string &message() const { return msg_; }

  private:
    std::string msg_;
};

} // namespace gentest

namespace gentest::detail {

// Framework assertions already carry a diagnostic in the owning case.
class recorded_assertion : public assertion {
  public:
    using assertion::assertion;
};

// Like skip and assertion, this must bypass user std::exception handlers.
class blocked_exception {
  public:
    explicit blocked_exception(std::string reason) : reason_(std::move(reason)) {}
    [[nodiscard]] auto reason() const -> const std::string & { return reason_; }

  private:
    std::string reason_;
};

// Xlib defines None as a macro.
#pragma push_macro("None")
#undef None
enum class CurrentContextRole : unsigned char {
    None,
    Owner,
    Adopted,
};
#pragma pop_macro("None")

} // namespace gentest::detail
