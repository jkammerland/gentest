#include "throw_with_exceptions.hpp"

#include <stdexcept>

namespace regressions {

void throw_runtime_error(const std::string &message) { throw std::runtime_error(message); }

void throw_int(int value) { throw value; }

} // namespace regressions
