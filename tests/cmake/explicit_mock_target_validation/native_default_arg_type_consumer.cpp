#include "native_default_arg_type_consumer.hpp"

#include "gentest/assertions.h"
#include "public/native_default_arg_type.hpp"

using namespace gentest::asserts;

void native_default_arg_type() {
    fixture::validation::mocks::TypeDefaultArgServiceMock mock;

    gentest::expect(mock, &fixture::validation::TypeDefaultArgService::value)
        .times(1)
        .with(fixture::validation::DefaultArgOptions{})
        .returns(17);
    EXPECT_EQ(mock.value(), 17);

    fixture::validation::mocks::PrivateDefaultArgServiceMock private_mock;
    EXPECT_CALL(private_mock, value).times(1).with(1, 5, 3).returns(18);
    EXPECT_CALL(private_mock, value).times(1).with(1, 2, 3).returns(19);
    fixture::validation::PrivateDefaultArgService &service = private_mock;
    EXPECT_EQ(service.value(), 18);
    EXPECT_EQ(private_mock.value(1, 2), 19);
}
