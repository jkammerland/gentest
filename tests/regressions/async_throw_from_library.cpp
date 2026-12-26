#include <stdexcept>

namespace regressions::async_local_teardown_noexceptions {

void throw_from_library() { throw std::runtime_error("exception from a library"); }

} // namespace regressions::async_local_teardown_noexceptions
