#include "gentest/async.h"
#include "gentest/attributes.h"

namespace smoke::sync_case_async_hooks {

struct Database : gentest::AsyncFixtureSetup {
    gentest::awaitable<> setUp() override { co_return; }
};

[[using gentest: test]]
void query(Database &) {}

} // namespace smoke::sync_case_async_hooks
