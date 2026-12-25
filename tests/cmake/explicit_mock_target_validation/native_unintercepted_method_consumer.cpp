#include "public/native_unsupported.hpp"

// close() is not virtual and only inherited, so the mock runs the original.
void expect_unintercepted_method() {
    fixture::ServiceMock service;
    EXPECT_CALL(service, open).times(0);
    EXPECT_CALL(service, close).times(0);
}
