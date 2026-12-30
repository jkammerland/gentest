#include "native_child.h" // Launch helpers for this example (namespace example).

#include <chrono>
#include <iostream>
#include <thread>
#include <utility>

using namespace std::chrono_literals;
constexpr gentest::ProducerIdentity identity{.id = 1, .generation = 1};

int main(int argc, char **argv) try {
    if (argc == 3) {
        auto              sink = gentest::NativeNotificationSink::attach(example::inheritedEndpoint(argv[2]), identity);
        gentest::Notifier request(sink, identity, 1);
        if (request.start("request") != gentest::NotifyResult::accepted ||
            request.progress("request validated") != gentest::NotifyResult::accepted)
            return 1;
        if (std::string_view(argv[1]) == "--stall")
            std::this_thread::sleep_for(1min);
        return request.finish() == gentest::NotifyResult::accepted && sink->close() ? 0 : 1;
    }

    auto           channel = gentest::NativeNotificationChannel::create();
    example::Child child(std::span(argv, 1), argc == 2 ? argv[1] : "--run", channel.producer.get());
    channel.producer   = {};
    auto       outcome = gentest::monitorNativeProcess(std::move(channel.monitor), child.get(), identity, {.inactivityTimeout = 500ms});
    const bool success = child.succeeded();
    if (outcome.failure)
        std::cerr << outcome.failure->label << " " << outcome.failure->detail << '\n';
    return success && !outcome.failure ? 0 : 1;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
