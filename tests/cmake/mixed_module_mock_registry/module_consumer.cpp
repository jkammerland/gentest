#include "consumer_api.hpp"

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
