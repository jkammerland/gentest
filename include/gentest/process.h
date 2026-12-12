#pragma once

#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

namespace gentest {

struct ProcessOptions {
    std::vector<std::string> command;
    // Empty readiness path means ready at launch. Without a stop path,
    // cancellation immediately terminates the owned process scope.
    std::filesystem::path     readyFile;
    std::filesystem::path     stopFile;
    std::chrono::milliseconds startupTimeout{10000};
    std::chrono::milliseconds timeout{30000};
    std::chrono::milliseconds grace{1000};
};

enum class ProcessExit { exited, signaled, launchFailed, startupTimeout, timedOut, forcedStop, supervisionFailed };

struct ProcessResult {
    ProcessExit                  exit{ProcessExit::supervisionFailed};
    unsigned long                status{};
    bool                         ready{};
    std::string                  diagnostic;
    std::vector<std::error_code> cleanupErrors;

    [[nodiscard]] bool success() const noexcept { return ready && exit == ProcessExit::exited && status == 0 && cleanupErrors.empty(); }
};

// A single owner for one process scope. The worker enforces deadlines
// independently of the caller. Destruction requests stop and joins it.
class Process {
  public:
    explicit Process(ProcessOptions options);
    ~Process();
    Process(const Process &)            = delete;
    Process &operator=(const Process &) = delete;
    Process(Process &&) noexcept;
    Process &operator=(Process &&) noexcept;

    [[nodiscard]] bool                 ready() const;
    [[nodiscard]] bool                 finished() const;
    [[nodiscard]] bool                 waitReady() const;
    void                               requestStop() noexcept;
    [[nodiscard]] const ProcessResult &wait() const;
    [[nodiscard]] const ProcessResult &stop();

  private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace gentest
