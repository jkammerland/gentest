module gentest.story116.fixture_consumer;

import gentest;
import gentest.story116.fixture_provider;

namespace story116::consumer {

void observe_shared_state(SharedState &fixture) {
    gentest::asserts::EXPECT_EQ(fixture.setup_count, 1);
    gentest::asserts::EXPECT_EQ(fixture.value, 41);
}

} // namespace story116::consumer
