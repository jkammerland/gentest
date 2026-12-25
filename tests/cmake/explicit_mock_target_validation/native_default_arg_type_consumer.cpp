#include "native_default_arg_type_consumer.hpp"

#include "gentest/assertions.h"
#include "public/native_default_arg_type.hpp"

#include <string_view>

using namespace gentest::asserts;

namespace {

template <class Mock>
concept HasDefaultArgument = requires(Mock &mock) { mock.label(); } || requires(Mock &mock) { mock.field(); } ||
                             requires(Mock &mock) { mock.construct(); } || requires(Mock &mock) { mock.lookup(1); };

} // namespace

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

    using fixture::validation::DefaultArgLabel;
    using fixture::validation::DefaultArgToken;
    using UnrepeatableMock = fixture::validation::mocks::UnrepeatableDefaultArgServiceMock;
    static_assert(!HasDefaultArgument<UnrepeatableMock>);

    UnrepeatableMock unrepeatable_mock;
    EXPECT_CALL(unrepeatable_mock, label).times(1).invokes([](DefaultArgLabel label) {
        return label.text == std::string_view("kLabel") ? 20 : 0;
    });
    EXPECT_CALL(unrepeatable_mock, construct).times(1).invokes([](DefaultArgToken token) { return token.number; });
    EXPECT_CALL(unrepeatable_mock, lookup<int>).times(1).with(1, 2).returns(22);
    fixture::validation::UnrepeatableDefaultArgService<DefaultArgToken> &unrepeatable = unrepeatable_mock;
    EXPECT_EQ(unrepeatable.label(), 20);
    EXPECT_EQ(unrepeatable_mock.construct(DefaultArgToken(21)), 21);
    EXPECT_EQ(unrepeatable_mock.lookup(1, 2), 22);
}
