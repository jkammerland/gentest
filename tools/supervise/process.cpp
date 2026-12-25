#include "process.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <gentest/process.h>
#include <limits>
#include <stdexcept>
#include <thread>
#include <utility>

namespace gentest {
namespace {
namespace fs = std::filesystem;
using Clock  = std::chrono::steady_clock;
using namespace std::chrono_literals;

void publishStop(const fs::path &path) {
#ifdef _WIN32
    auto *file = ::_wfopen(path.c_str(), L"wbx");
#else
    auto *file = std::fopen(path.c_str(), "wbx");
#endif
    if (!file)
        throw std::system_error(errno, std::generic_category(), "create process stop marker");
    if (std::fclose(file) != 0)
        throw std::system_error(errno, std::generic_category(), "close process stop marker");
}

void validate(const ProcessOptions &options) {
    if (options.command.empty() || options.command.front().empty())
        throw std::invalid_argument("missing process command");
    for (const auto &arg : options.command)
        if (arg.find('\0') != std::string::npos)
            throw std::invalid_argument("embedded null in process argument");

    if (!options.workingDirectory.empty() && !options.workingDirectory.is_absolute())
        throw std::invalid_argument("process working directory must be absolute");
    if (options.environment) {
        for (const auto &[name, value] : *options.environment)
            if (name.empty() || name.find('=') != std::string::npos || name.find('\0') != std::string::npos ||
                value.find('\0') != std::string::npos)
                throw std::invalid_argument("invalid process environment entry");
    }
    for (const auto *path : {&options.workingDirectory, &options.readyFile, &options.stopFile})
        if (path->native().find(fs::path::value_type{}) != fs::path::string_type::npos)
            throw std::invalid_argument("embedded null in process path");

    for (auto duration : {options.startupTimeout, options.timeout, options.grace})
        if (duration <= 0ms || duration > std::chrono::milliseconds(std::numeric_limits<int>::max()))
            throw std::invalid_argument("process durations must be positive and fit in a signed int in milliseconds");

    for (const auto *path : {&options.readyFile, &options.stopFile})
        if (!path->empty() && (!path->is_absolute() || fs::exists(fs::symlink_status(*path))))
            throw std::invalid_argument("process markers require fresh absolute paths");
    if (!options.readyFile.empty() && options.readyFile.lexically_normal() == options.stopFile.lexically_normal())
        throw std::invalid_argument("process markers must be distinct");
}
} // namespace

struct Process::State {
    enum Phase : unsigned { starting = 0, running = 1, done = 2 };
    std::atomic<unsigned> phase{starting};
    std::atomic<bool>     cancel{};
    std::atomic<bool>     attempted{};
    ProcessResult         result;
    std::thread           worker;

    explicit State(ProcessOptions options) {
        validate(options);
        // Cleanup runs on exceptional paths too. Reserve all three possible
        // errors (process group, direct child, guardian) before launch.
        result.cleanupErrors.reserve(3);
        worker = std::thread([this, options = std::move(options)] { run(options); });
        // The child inherits the environment, directory and streams at launch.
        // Keep the caller from changing them until then.
        attempted.wait(false);
    }
    ~State() {
        cancel.store(true);
        worker.join();
    }
    State(const State &)            = delete;
    State &operator=(const State &) = delete;

    void reportAttempt() {
        attempted.store(true);
        attempted.notify_all();
    }

    void run(const ProcessOptions &options) {
        bool launched = false;
        try {
            supervisor::Deadlines deadlines{.active = Clock::now() + options.startupTimeout};

            const auto observeReady = [&] {
                if (!result.ready && (options.readyFile.empty() || fs::is_regular_file(fs::symlink_status(options.readyFile)))) {
                    if (!options.readyFile.empty() && !options.stopFile.empty() && fs::exists(fs::symlink_status(options.stopFile)) &&
                        fs::equivalent(options.readyFile, options.stopFile))
                        throw std::invalid_argument("process markers must be distinct");
                    result.ready     = true;
                    deadlines.active = Clock::now() + options.timeout;
                    phase.store(running);
                    phase.notify_all();
                }
            };
            supervisor::Owner owner{.launched =
                                        [&] {
                                            launched = true;
                                            observeReady();
                                            reportAttempt();
                                        },
                                    .cleanupErrors = result.cleanupErrors,
                                    .options       = options,
                                    .result        = result};

            const auto nextDeadline = [&] {
                const auto now = Clock::now();
                if (now >= deadlines.earliest())
                    return deadlines.earliest();

                observeReady();
                if (cancel.load() && deadlines.stop == Clock::time_point::max()) {
                    if (options.stopFile.empty()) {
                        deadlines.stop = now;
                        return deadlines.stop;
                    }
                    publishStop(options.stopFile);
                    deadlines.stop = now + options.grace;
                }
                return deadlines.earliest();
            };

            const auto child = supervisor::runChild(options.command, {}, nextDeadline, 2ms, &owner);
            result.status    = child.status;
            if (child.exit == supervisor::ChildExit::timedOut) {
                result.exit = deadlines.stop <= deadlines.active ? ProcessExit::forcedStop
                              : result.ready                     ? ProcessExit::timedOut
                                                                 : ProcessExit::startupTimeout;
            } else {
                // A short-lived child may publish readiness and exit in one tick.
                observeReady();
                result.exit = child.exit == supervisor::ChildExit::exited ? ProcessExit::exited : ProcessExit::signaled;
            }
        } catch (const std::exception &error) {
            result.exit       = launched ? ProcessExit::supervisionFailed : ProcessExit::launchFailed;
            result.diagnostic = error.what();
        }

        // Publish the immutable result even when launch or marker access fails.
        phase.fetch_or(done);
        phase.notify_all();
        reportAttempt();
    }
};

Process::Process(ProcessOptions options) : state_(std::make_unique<State>(std::move(options))) {}
Process::~Process()                              = default;
Process::Process(Process &&) noexcept            = default;
Process &Process::operator=(Process &&) noexcept = default;

bool Process::ready() const { return (state_->phase.load() & State::running) != 0; }
bool Process::finished() const { return (state_->phase.load() & State::done) != 0; }
bool Process::waitReady() const {
    state_->phase.wait(State::starting);
    return ready();
}

void                 Process::requestStop() noexcept { state_->cancel.store(true); }
const ProcessResult &Process::wait() const {
    state_->phase.wait(State::starting);
    state_->phase.wait(State::running);
    return state_->result;
}
const ProcessResult &Process::stop() {
    requestStop();
    return wait();
}
} // namespace gentest
