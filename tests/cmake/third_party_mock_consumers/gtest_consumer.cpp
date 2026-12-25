#include "public/real_gmock_mocks.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

TEST(GeneratedGMockConsumer, UsesGeneratedMockClass) {
    using fixture::third_party::Calculator;
    using fixture::third_party::mocks::CalculatorMock;

    CalculatorMock mock;
    Calculator    *calculator = &mock;

    EXPECT_CALL(mock, add(2, 3)).WillOnce(::testing::Return(5));
    EXPECT_EQ(calculator->add(2, 3), 5);

    EXPECT_CALL(mock, increment(41)).WillOnce(::testing::Return(42));
    EXPECT_EQ(mock.increment(), 42);

    EXPECT_CALL(mock, name()).WillOnce(::testing::Return(std::string{"generated"}));
    EXPECT_EQ(calculator->name(), "generated");
}

TEST(GeneratedGMockConsumer, HandlesIndirectTemplateTypes) {
    using fixture::third_party::ResourceFactory;
    using fixture::third_party::aliases::IntPair;
    using fixture::third_party::aliases::PairBatch;
    using fixture::third_party::mocks::ResourceFactoryMock;
    using ::testing::ByMove;
    using ::testing::ElementsAre;
    using ::testing::Pointee;
    using ::testing::Return;
    using ::testing::ReturnRef;

    ResourceFactoryMock mock;
    ResourceFactory    *factory = &mock;

    EXPECT_CALL(mock, make("unit")).WillOnce(Return(ByMove(std::make_unique<int>(42))));
    auto owned = factory->make("unit");
    ASSERT_NE(owned, nullptr);
    EXPECT_EQ(*owned, 42);

    int stored = 17;
    EXPECT_CALL(mock, value()).WillOnce(ReturnRef(stored));
    EXPECT_EQ(&factory->value(), &stored);

    EXPECT_CALL(mock, combine(ElementsAre(IntPair{1, 2}, IntPair{3, 4}))).WillOnce(Return(IntPair{4, 6}));
    EXPECT_EQ(factory->combine(PairBatch{IntPair{1, 2}, IntPair{3, 4}}), (IntPair{4, 6}));

    EXPECT_CALL(mock, consume(Pointee(9))).WillOnce(Return(true));
    EXPECT_TRUE(factory->consume(std::make_unique<int>(9)));
}

TEST(GeneratedGMockConsumer, HandlesInheritedVirtualAliases) {
    using fixture::third_party::InheritedWorkflow;
    using fixture::third_party::aliases::IntPair;
    using fixture::third_party::mocks::InheritedWorkflowMock;
    using ::testing::Return;

    InheritedWorkflowMock mock;
    InheritedWorkflow    *workflow = &mock;

    EXPECT_CALL(mock, inherited(8)).WillOnce(Return(13));
    EXPECT_EQ(workflow->inherited(8), 13);

    EXPECT_CALL(mock, label()).WillOnce(Return(std::string{"gtest"}));
    EXPECT_EQ(workflow->label(), "gtest");

    EXPECT_CALL(mock, finish(IntPair{21, 34})).WillOnce(Return(55));
    EXPECT_EQ(workflow->finish(IntPair{21, 34}), 55);

    EXPECT_CALL(mock, cancel(89)).WillOnce(Return(1)).WillOnce(Return(2));
    EXPECT_EQ(static_cast<fixture::third_party::WorkflowBase *>(workflow)->cancel(89), 1);
    EXPECT_EQ(static_cast<fixture::third_party::Cancellable *>(workflow)->cancel(89), 2);
}

TEST(GeneratedGMockConsumer, HandlesRestrictedMembers) {
    using fixture::third_party::Gateway;
    using fixture::third_party::mocks::GatewayMock;
    using ::testing::Field;
    using ::testing::Return;

    GatewayMock mock(2);
    EXPECT_EQ(mock.hops, 20);
    EXPECT_EQ(GatewayMock(Gateway::key, 3).hops, 3);

    EXPECT_CALL(mock, route(Field(&Gateway::Target::port, 80), 4)).WillOnce(Return(5));
    EXPECT_EQ(mock.route({80}, 4), 5);

    EXPECT_CALL(mock, cancel(1)).WillOnce(Return(6));
    EXPECT_EQ(cancel_all(mock), 6);

    fixture::third_party::mocks::CourierMock courier;
    EXPECT_CALL(courier, record(7)).WillOnce(Return(8));
    EXPECT_EQ(courier.Courier::deliver(7), 8);
}

TEST(GeneratedGMockConsumer, HandlesInheritedConstructors) {
    using fixture::third_party::mocks::LocalEndpointMock;
    using fixture::third_party::mocks::RemoteEndpointMock;
    using ::testing::Return;

    RemoteEndpointMock remote;
    EXPECT_EQ(remote.retries, 3);
    EXPECT_EQ(RemoteEndpointMock(5).retries, 5);
    EXPECT_CALL(remote, ping()).WillOnce(Return(1));
    EXPECT_EQ(remote.ping(), 1);

    LocalEndpointMock local;
    LocalEndpointMock with_argument(5);
    EXPECT_CALL(local, ping()).WillOnce(Return(2));
    EXPECT_CALL(with_argument, ping()).WillOnce(Return(3));
    EXPECT_EQ(local.ping(), 2);
    EXPECT_EQ(with_argument.ping(), 3);
    static_assert(!std::is_constructible_v<LocalEndpointMock, std::string>);
}

} // namespace
