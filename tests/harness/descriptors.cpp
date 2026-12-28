#include "gentest/harness.h"
#include "harness/common.h"
#include "results.h"

#include <csignal>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sys/stat.h>

namespace {
using namespace gentest::harness;
using namespace gentest::harness::detail;
using gentest::awaitable;
using harness_tests::signaledBy;

void require(bool condition, const std::string &message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct Directory {
    char path[64] = "/tmp/gentest-descriptors-XXXXXX";
    Directory() { systemCheck(::mkdtemp(path) != nullptr, "create descriptor test directory"); }
    ~Directory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
    auto file(std::string_view name, std::string_view contents = {}) const -> Fd {
        Fd fd(::open((std::string(path) + "/" + std::string(name)).c_str(), O_CREAT | O_TRUNC | O_RDWR | O_CLOEXEC, 0600));
        systemCheck(fd.value >= 0, "create descriptor test file");
        systemCheck(::write(fd.value, contents.data(), contents.size()) == static_cast<ssize_t>(contents.size()), "write fixture file");
        return fd;
    }
    auto read(std::string_view name) const -> std::string {
        std::ifstream input(std::string(path) + "/" + std::string(name));
        require(input.good(), "read output fixture");
        return {std::istreambuf_iterator<char>(input), {}};
    }
};

auto specification(std::size_t count = 1) -> SessionSpec {
    SessionSpec spec;
    spec.topology.nodes.push_back({.name = "host"});
    spec.programs.resize(count);
    for (auto &program : spec.programs) {
        program.node    = "host";
        program.command = {HARNESS_DESCRIPTOR_PEER, "descriptors"};
    }
    return spec;
}

auto reject(SessionSpec spec, std::string_view text) -> awaitable<> {
    bool rejected = false;
    try {
        (void)co_await Session::start(std::move(spec));
    } catch (const std::exception &error) { rejected = std::string_view(error.what()).find(text) != std::string_view::npos; }
    require(rejected, "startup did not reject invalid input: " + std::string(text));
}

auto preflight() -> awaitable<> {
    Directory directory;
    auto      file = directory.file("input", "input");
    for (int target : {-1, 0, 2, 3, 8, 256}) {
        auto spec                     = specification();
        spec.programs[0].inheritedFds = {{file.value, target}};
        co_await reject(std::move(spec), "target");
    }
    auto spec                     = specification();
    spec.programs[0].inheritedFds = {{file.value, 72}, {file.value, 72}};
    co_await reject(std::move(spec), "duplicate");
    spec = specification();
    spec.programs[0].inheritedFds.resize(9, {file.value, 72});
    co_await reject(std::move(spec), "count");

    // Closed descriptors must be checked before channel creation can reuse them.
    const int closed = ::dup(file.value);
    systemCheck(closed >= 0, "duplicate validation fixture");
    ::close(closed);
    spec                          = specification();
    spec.programs[0].inheritedFds = {{closed, 72}};
    co_await reject(std::move(spec), "borrowed descriptor");
    spec                              = specification();
    spec.programs[0].standardOutputFd = -1;
    co_await reject(std::move(spec), "borrowed descriptor");
    Fd readOnly(::open((std::string(directory.path) + "/input").c_str(), O_RDONLY | O_CLOEXEC));
    spec                             = specification();
    spec.programs[0].standardErrorFd = readOnly.value;
    co_await reject(std::move(spec), "writable regular file");
    int pipes[2];
    systemCheck(::pipe2(pipes, O_CLOEXEC) == 0, "create output validation pipe");
    Fd pipeRead(pipes[0]), pipeWrite(pipes[1]);
    spec                              = specification();
    spec.programs[0].standardOutputFd = pipeWrite.value;
    co_await reject(std::move(spec), "writable regular file");
    Fd anchor(::open(directory.path, O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    spec                              = specification();
    spec.programs[0].standardOutputFd = anchor.value;
    co_await reject(std::move(spec), "writable regular file");

    for (auto limits : {ResourceLimits{.openFiles = 8}, ResourceLimits{.cpuSeconds = 0}, ResourceLimits{.coreBytes = UINT64_MAX}}) {
        spec                    = specification();
        spec.programs[0].limits = limits;
        co_await reject(std::move(spec), "resource limit");
    }
    spec                          = specification();
    spec.programs[0].inheritedFds = {{file.value, 91}};
    spec.programs[0].limits       = ResourceLimits{.openFiles = 91};
    co_await reject(std::move(spec), "resource limit");
    spec = specification();
    spec.programs[0].command.push_back(std::string(3000, 'a'));
    spec.programs[0].extraEnvironment.emplace("PAYLOAD", std::string(1500, 'b'));
    co_await reject(std::move(spec), "payload");
    spec                                 = specification();
    spec.topology.nodes[0].bridgeAddress = std::string(4090, 'x');
    co_await reject(std::move(spec), "payload");
    spec = specification();
    spec.programs[0].extraEnvironment.emplace("GENTEST_HARNESS_CHANNEL", "9,10,11");
    co_await reject(std::move(spec), "environment");
    spec = specification();
    spec.programs[0].command.push_back(std::string("bad\0argument", 12));
    co_await reject(std::move(spec), "NUL");
}

auto ownership() -> awaitable<> {
    Directory directory;
    auto      alpha = directory.file("alpha", "alpha");
    auto      beta  = directory.file("beta", "beta");
    auto      spec  = specification(2);

    // Two programs put the retained table at 13. These mappings exchange its
    // first two entries, while 255 exercises the top supported child target.
    spec.programs[0].inheritedFds = {{alpha.value, 14}, {beta.value, 13}, {alpha.value, 255}};
    spec.programs[0].command.insert(spec.programs[0].command.end(), {"14", "alpha", "13", "beta", "255", "alpha"});
    spec.programs[1].inheritedFds = {{beta.value, 83}};
    spec.programs[1].command.insert(spec.programs[1].command.end(), {"83", "beta"});
    auto session = co_await Session::start(std::move(spec));
    alpha.reset();
    beta.reset();
    for (std::size_t i = 0; i != 2; ++i) {
        co_await session.launch(i);
        const auto result = co_await session.wait(i);
        require(result.success(), "descriptor mapping/leak check failed: " + result.standardError.bytes);
    }
    co_await session.stop();

    // Maximum table size crosses the former fixed relocation floor of 128.
    auto input  = directory.file("many", "many");
    auto output = directory.file("log");
    spec        = specification(16);
    for (auto &program : spec.programs) {
        for (int target = 230; target != 238; ++target) {
            program.inheritedFds.push_back({input.value, target});
            program.command.insert(program.command.end(), {std::to_string(target), "many"});
        }
        program.standardOutputFd = output.value;
        program.standardErrorFd  = output.value;
    }
    session = co_await Session::start(std::move(spec));
    input.reset();
    output.reset();
    for (std::size_t i = 0; i != 16; ++i) {
        co_await session.launch(i);
        require((co_await session.wait(i)).success(), "maximum descriptor table failed: " + directory.read("log"));
    }
    co_await session.stop();
}

auto anchorAndOutput() -> awaitable<> {
    Directory directory;
    std::filesystem::create_directory(std::string(directory.path) + "/anchor");
    { auto file = directory.file("anchor/token", "original"); }
    Fd   anchor(::open((std::string(directory.path) + "/anchor").c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    auto spec                     = specification(2);
    spec.programs[0].command      = {HARNESS_DESCRIPTOR_PEER, "anchor", "103"};
    spec.programs[0].inheritedFds = {{anchor.value, 103}};
    auto output                   = directory.file("stdout", "prefix:");
    systemCheck(::fcntl(output.value, F_SETFL, O_APPEND) == 0, "set append output");
    systemCheck(::lseek(output.value, 0, SEEK_SET) == 0, "rewind append fixture");
    auto error                        = directory.file("stderr");
    spec.programs[1].command          = {HARNESS_DESCRIPTOR_PEER, "output"};
    spec.programs[1].standardOutputFd = output.value;
    spec.programs[1].standardErrorFd  = error.value;
    auto session                      = co_await Session::start(std::move(spec));
    anchor.reset();
    output.reset();
    error.reset();
    std::filesystem::rename(std::string(directory.path) + "/anchor", std::string(directory.path) + "/old");
    std::filesystem::create_directory(std::string(directory.path) + "/anchor");
    { auto file = directory.file("anchor/token", "replacement"); }
    co_await session.launch(0);
    require((co_await session.wait(0)).success(), "directory anchor did not survive replacement");
    co_await session.launch(1);
    const auto result = co_await session.wait(1);
    require(result.success() && !result.standardOutput.truncated && result.standardOutput.bytes.empty() &&
                result.standardError.bytes.empty(),
            "redirected output reported a capture tail");
    require(directory.read("stdout") == "prefix:" + std::string(12000, 'a') + "stdout end\n", "stdout log is incomplete");
    require(directory.read("stderr") == std::string(9000, 'b') + "stderr end\n", "stderr log is incomplete");
    co_await session.stop();

    // Redirecting only stdout must retain the ordinary stderr capture semantics.
    output                            = directory.file("mixed");
    spec                              = specification();
    spec.programs[0].command          = {HARNESS_DESCRIPTOR_PEER, "output"};
    spec.programs[0].standardOutputFd = output.value;
    session                           = co_await Session::start(std::move(spec));
    co_await session.launch(0);
    const auto mixed = co_await session.wait(0);
    require(mixed.success() && !mixed.standardOutput.truncated && mixed.standardOutput.bytes.empty() && mixed.standardError.truncated &&
                mixed.standardError.bytes.size() == 1500 && mixed.standardError.bytes.ends_with("stderr end\n"),
            "mixed output capture differs");
    co_await session.stop();
}

auto resourceLimits() -> awaitable<> {
    Directory directory;
    auto      input = directory.file("limit-input", "bounded");
    Fd        high(::fcntl(input.value, F_DUPFD_CLOEXEC, 512));
    systemCheck(high.value >= 0, "create high descriptor source");
    auto mapped                     = specification();
    mapped.programs[0].inheritedFds = {{high.value, 62}};
    mapped.programs[0].command.insert(mapped.programs[0].command.end(), {"62", "bounded"});
    mapped.programs[0].limits = ResourceLimits{.openFiles = 64};
    auto bounded              = co_await Session::start(std::move(mapped));
    high.reset();
    co_await bounded.launch(0);
    const auto mappedResult = co_await bounded.wait(0);
    require(mappedResult.success(), "mapping under reduced descriptor limit failed: " + mappedResult.standardError.bytes);
    co_await bounded.stop();

    auto spec = specification(2);
    for (auto &program : spec.programs) {
        program.command = {HARNESS_DESCRIPTOR_PEER, "limits"};
    }
    spec.programs[0].limits = ResourceLimits{.coreBytes = 0, .openFiles = 64, .fileBytes = 2048, .cpuSeconds = 3};
    for (const auto value : {0, 64, 2048, 3}) {
        spec.programs[0].command.insert(spec.programs[0].command.end(), 2, std::to_string(value));
    }
    for (const auto resource : limitResources) {
        rlimit limit{};
        systemCheck(::getrlimit(resource, &limit) == 0, "inspect inherited limits");
        spec.programs[1].command.insert(spec.programs[1].command.end(), {std::to_string(limit.rlim_cur), std::to_string(limit.rlim_max)});
    }
    auto session = co_await Session::start(std::move(spec));
    for (std::size_t i = 0; i != 2; ++i) {
        co_await session.launch(i);
        const auto result = co_await session.wait(i);
        require(result.success(), "child limits mismatch: " + result.standardError.bytes);
    }
    co_await session.stop();

    auto output                       = directory.file("capped");
    spec                              = specification(2);
    spec.programs[0].command          = {HARNESS_DESCRIPTOR_PEER, "file-cap"};
    spec.programs[0].standardOutputFd = output.value;
    spec.programs[0].limits           = ResourceLimits{.coreBytes = 0, .fileBytes = 2048};
    spec.programs[1].command          = {HARNESS_DESCRIPTOR_PEER, "cpu-cap"};
    spec.programs[1].limits           = ResourceLimits{.coreBytes = 0, .cpuSeconds = 1};
    session                           = co_await Session::start(std::move(spec));
    co_await session.launch(0);
    const auto capped = co_await session.wait(0);
    require(signaledBy(capped, SIGXFSZ) && !capped.success(), "file limit did not report SIGXFSZ");
    require(directory.read("capped") == std::string(2048, 'x'), "file limit did not bound output");
    co_await session.launch(1);
    require(signaledBy(co_await session.wait(1), SIGKILL), "CPU hard limit did not terminate the child");
    co_await session.stop();

    // The log is already full, so the child can't write why it failed to start.
    const auto log                   = directory.file("full");
    spec                             = specification();
    spec.programs[0].command         = {"/gentest-missing-program"};
    spec.programs[0].standardErrorFd = log.value;
    spec.programs[0].limits          = ResourceLimits{.coreBytes = 0, .fileBytes = 0};
    session                          = co_await Session::start(std::move(spec));
    co_await session.launch(0);
    const auto missing = co_await session.wait(0);
    require(missing.exit == gentest::ProcessExit::launchFailed && !missing.ready, "a full log hid the launch failure");
    require(missing.diagnostic.find("/gentest-missing-program") != std::string::npos, "launch failure lost its reason");
    co_await session.stop();
}

auto messageBoundary() -> awaitable<> {
    auto spec = specification();
    // Independent accounting of the launch envelope: fixed integer and string
    // prefixes total 64 bytes, plus node, mode, executable and argument data.
    constexpr std::size_t framing = 64;
    const auto fixed = framing + spec.programs[0].node.size() + spec.programs[0].command[0].size() + spec.programs[0].command[1].size();
    require(fixed < Channel::maxPayload, "fixture path leaves no command payload");
    spec.programs[0].command.push_back(std::string(Channel::maxPayload - fixed, 'z'));
    auto session = co_await Session::start(spec);
    co_await session.stop();
    spec.programs[0].command.back().push_back('z');
    co_await reject(std::move(spec), "payload");
}

auto setupFailure() -> awaitable<> {
    Directory directory;
    auto      output                  = directory.file("setup-error");
    auto      spec                    = specification();
    spec.programs[0].standardErrorFd  = output.value;
    spec.programs[0].workingDirectory = std::string(directory.path) + "/missing";
    auto session                      = co_await Session::start(std::move(spec));
    bool failed                       = false;
    try {
        co_await session.launch(0);
    } catch (const std::exception &error) {
        failed = std::string_view(error.what()).find("child working directory") != std::string_view::npos;
    }
    require(failed, "redirected setup error was not reported to launch");
    require(directory.read("setup-error").find("child working directory") != std::string::npos, "redirected setup diagnostic missing");

    // Failed configuration after descriptor retention must release session fds.
    const auto countFds = [] {
        return std::distance(std::filesystem::directory_iterator("/proc/self/fd"), std::filesystem::directory_iterator{});
    };
    const auto before                 = countFds();
    spec                              = specification();
    spec.programs[0].standardOutputFd = output.value;
    spec.topology.nodes.push_back({.name = "second", .bridgeAddress = "invalid"});
    co_await reject(std::move(spec), "namespace command failed: ip");
    require(countFds() == before, "partial startup leaked descriptors");
}

// A runner may start with closed standard streams. Its later output must not
// reach a session descriptor that took one of those numbers.
auto closedStandardStreams() -> awaitable<> {
    for (int fd : {STDOUT_FILENO, STDERR_FILENO}) {
        ::close(fd);
    }
    auto spec                = specification();
    spec.programs[0].command = {"/bin/true"};
    auto session             = co_await Session::start(std::move(spec));
    for (int fd : {STDOUT_FILENO, STDERR_FILENO}) {
        (void)!::write(fd, std::string(4096, 'x').data(), 4096);
    }
    co_await session.launch(0);
    require((co_await session.wait(0)).success(), "runner output disturbed the session");
    co_await session.stop();
}

// Nothing in the test process may keep a passed pipe open after stop().
auto endOfFile() -> awaitable<> {
    int pipes[2];
    systemCheck(::pipe2(pipes, O_CLOEXEC | O_NONBLOCK) == 0, "create inherited pipe");
    Fd   reader(pipes[0]), writer(pipes[1]);
    auto spec                     = specification();
    spec.programs[0].command      = {"/bin/true"};
    spec.programs[0].inheritedFds = {{writer.value, 72}};
    auto session                  = co_await Session::start(std::move(spec));
    writer.reset();
    co_await session.launch(0);
    require((co_await session.wait(0)).success(), "program with an inherited pipe failed");
    co_await session.stop();
    char byte{};
    require(::read(reader.value, &byte, 1) == 0, "a stopped session kept an inherited pipe open");
}

auto run(std::string_view mode) -> awaitable<> {
    if (mode == "preflight") {
        co_await preflight();
    } else if (mode == "ownership") {
        co_await ownership();
    } else if (mode == "output") {
        co_await anchorAndOutput();
    } else if (mode == "limits") {
        co_await resourceLimits();
    } else if (mode == "cleanup") {
        co_await setupFailure();
    } else if (mode == "boundary") {
        co_await messageBoundary();
    } else if (mode == "closed_streams") {
        co_await closedStandardStreams();
    } else if (mode == "end_of_file") {
        co_await endOfFile();
    } else {
        throw std::runtime_error("unknown descriptor regression mode");
    }
}
} // namespace

int main(int argc, char **argv) {
    std::string error;
    if (argc != 2 || !gentest::detail::run_async_task_blocking(run(argv[1]), "descriptors", error)) {
        std::cerr << error << '\n';
        return 1;
    }
    return 0;
}
