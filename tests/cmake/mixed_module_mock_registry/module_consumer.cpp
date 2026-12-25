#include "consumer_api.hpp"

#include <string_view>

import gentest.mixed_module_mocks;

auto run_module_mocks() -> bool {
    mixmod::mocks::ServiceMock    module_service;
    extramod::mocks::WorkerMock   extra_worker;
    extramod::mocks::CourierMock  courier(5);
    sameblock::mocks::ServiceMock same_block_service;

    gentest::expect(module_service, &mixmod::Service::compute).times(1).with(6).returns(10);
    gentest::expect<&mixmod::Service::round<char>>(module_service, "::mixmod::Service::round<char>").times(1).with('a').returns(11);
    gentest::expect<&mixmod::Service::scale<int>>(module_service, "::mixmod::Service::scale<int>").times(1).with(5).returns(13L);
    gentest::expect(extra_worker, &extramod::Worker::run).times(1).with(3).returns(12);
    gentest::expect(courier, &extramod::Courier::deliver).times(1).returns(15);
    gentest::expect(same_block_service, &sameblock::Service::compute).times(1).with(9).returns(14);

    mixmod::Service    &module_base     = module_service;
    extramod::Worker   &extra_base      = extra_worker;
    sameblock::Service &same_block_base = same_block_service;
    return module_base.compute(6) == 10 && module_service.round('a') == 11 && module_service.scale(5) == 13L && extra_base.run(3) == 12 &&
           courier.deliver() == 15 && same_block_base.compute(9) == 14;
}

// The mocked classes inherit methods from a class whose module they do not
// import, and from one in the global module fragment of another module.
auto run_imported_base_mocks() -> bool {
    basemod::mocks::LifecycleMock lifecycle;
    gentest::expect(lifecycle, &basemod::Lifecycle::start).times(1).with(1).returns(5);

    basemod::mocks::ServiceMock service;
    gentest::expect(service, &basemod::Service::compute).times(1).with(1).returns(10);
    gentest::expect(service, &basemod::Service::start).times(1).with(2).returns(20);
    gentest::expect(service, &basemod::Service::state).times(1).returns(30);
    gentest::expect(service, &basemod::Component::id).times(1).returns(40);

    basemod::mocks::NetFailureMock failure;
    gentest::expect(failure, &basemod::Failure::code).times(1).returns(50);
    gentest::expect(failure, &basemod::NetFailure::retry).times(1).returns(true);
    gentest::expect(failure, &basemod::NetFailure::what).times(1).returns("mocked");

    basemod::Lifecycle  &lifecycle_base = lifecycle;
    basemod::Service    &service_base   = service;
    basemod::NetFailure &failure_base   = failure;
    return lifecycle_base.start(1) == 5 && service_base.compute(1) == 10 && service_base.start(2) == 20 && service_base.state() == 30 &&
           service_base.id() == 40 && failure_base.code() == 50 && failure_base.retry() &&
           std::string_view{failure_base.what()} == "mocked";
}
