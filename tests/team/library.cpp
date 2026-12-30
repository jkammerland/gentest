// A library that a function of a team loads. It doesn't use gentest.

#include <cstdlib>
#if defined(_WIN32)
#define TEAM_TEST_EXPORT extern "C" __declspec(dllexport)
#else
#define TEAM_TEST_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace {

struct AtExit {
    bool aborts = false;
    ~AtExit() {
        if (aborts)
            std::abort();
    }
};
AtExit at_exit;

} // namespace

TEAM_TEST_EXPORT void abortAtExit() { at_exit.aborts = true; }
