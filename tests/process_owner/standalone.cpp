#include <gentest/process.h>
#include <iostream>
#include <string_view>

// The child writes a literal argument so each backend exercises argv transport,
// capture and reaping without a separate helper or the Gentest runner.
int main(int argc, char **argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--echo") {
        std::cout << argv[2];
        return 0;
    }
    if (argc != 1)
        return 2;

    gentest::Process child({.command = {argv[0], "--echo", "standalone child"}, .standardOutput = gentest::ProcessStream::capture});
    const auto      &result = child.wait();
    if (!result.success() || result.standardOutput.truncated || result.standardOutput.bytes != "standalone child") {
        std::cerr << "Unexpected child result: " << result.diagnostic << " stdout=" << result.standardOutput.bytes << '\n';
        return 1;
    }
    return 0;
}
