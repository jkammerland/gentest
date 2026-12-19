#include "gentest/test.h"

// Ordinary tests can report progress without including the transport API.
int main() {
    const auto events = gentest::currentNotifier();
    if (events.active() || events.progress("step") != gentest::NotifyResult::disabled)
        return 1;
    return events.allowSilenceFor(std::chrono::seconds(1)) == gentest::NotifyResult::disabled ? 0 : 1;
}
