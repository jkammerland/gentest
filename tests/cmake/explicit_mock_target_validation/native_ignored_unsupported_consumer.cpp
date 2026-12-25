#include "native_ignored_unsupported_consumer.hpp"

#include "gentest/assertions.h"
#include "public/native_ignored_unsupported.hpp"

using namespace gentest::asserts;

void native_ignored_unsupported() {
    fixture::validation::mocks::IgnoredUnsupportedServiceMock mock;

    EXPECT_CALL(mock, value).times(1).returns(7);
    fixture::validation::IgnoredUnsupportedService *service = &mock;
    EXPECT_EQ(service->value(), 7);

    // The mock leaves these methods to the target.
    EXPECT_EQ(mock.doubled(2), 4);
    EXPECT_EQ(service->unlock(mock.key()), 8);
}
