#include <string_view>

import gentest;
import lifecycle;

int main(int argc, char **argv) {
    if (argc > 1 && std::string_view(argv[1]) == "--fail-async") {
        lifecycle::fail_async = true;
        argv[1]               = argv[0];
        --argc;
        ++argv;
    }
    const int result = gentest::run_all_tests(argc, argv);

    // Check teardown after the runner has released shared fixtures.
    using namespace lifecycle;
    if (global_setups != 1 || global_teardowns != 1 || suite_setups != 1 || suite_teardowns != 1) {
        return 2;
    }
    if (calls != 4 || local_setups != 2 || local_teardowns != 2) {
        return 3;
    }
    return benches > 0 && jitters > 0 ? result : 4;
}
