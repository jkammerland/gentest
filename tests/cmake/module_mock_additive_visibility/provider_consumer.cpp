#include "consumer_api.hpp"

#include <cstdarg>

import gentest.additive_provider_mocks;

static int call_format(provider::Service &service, const char *pattern, ...) {
    va_list arguments;
    va_start(arguments, pattern);
    const int result = service.format(pattern, arguments);
    va_end(arguments);
    return result;
}

auto run_provider_self() -> bool {
    provider::mocks::ServiceMock service;
    gentest::expect(service, &provider::Service::compute).times(1).with(3).returns(5);
    gentest::expect(service, &provider::Service::format).times(1).invokes([](const char *, va_list arguments) {
        return va_arg(arguments, int);
    });
    gentest::expect(service, &provider::Service::fill).times(1).with(3U).returns(6);

    provider::Service &base = service;
    return base.compute(3) == 5 && call_format(base, "%d", 7) == 7 && service.fill() == 6;
}
