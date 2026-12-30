#pragma once

#include <gentest/attributes.h>
#include <gentest/runner.h>
#include <gentest/temporary_directory.h>

namespace process_examples {
[[gentest::test]] void                     service(gentest::TemporaryDirectory &work);
[[gentest::test]] gentest::awaitable<void> async_worker();
} // namespace process_examples
