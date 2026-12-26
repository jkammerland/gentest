#include "cases.hpp"

#include <iostream>
#include <thread>

namespace report_stream {

void Shared::setUp() { gentest::log("shared setup marker"); }
void Shared::tearDown() { gentest::log("shared teardown marker"); }
void Local::setUp() { gentest::log("local setup marker"); }

void Local::tearDown() {
    gentest::log("local teardown marker");
    gentest::asserts::EXPECT_FALSE(fail_teardown, "deliberate teardown failure");
}

void success(Local &, Shared &) {
    gentest::log("body marker");

    // Adopted workers must use the same diagnostic channel as their owner.
    const auto  context = gentest::get_current_context();
    std::thread worker([context] {
        auto lease = gentest::set_current_context(context);
        gentest::log("worker marker");
    });
    worker.join();
}

void failure(Local &sample, Shared &shared) {
    success(sample, shared);
    sample.fail_teardown = true;
}

// Code under test can leave std::cout formatting integers in hexadecimal and in an error state.
void streamState(Local &sample, Shared &shared) {
    failure(sample, shared);
    std::cout << std::hex << std::showbase;
    std::cout.setstate(std::ios::badbit);
}

void ordinary() { gentest::log("ordinary marker"); }

} // namespace report_stream
