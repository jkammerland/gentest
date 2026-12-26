#pragma once

#include <chrono>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace gentest {

enum class ProcessStream { inherit, discard, capture };

struct ProcessOptions {
    std::vector<std::string> command;
    // Empty readiness path means ready at launch. Without a stop path,
    // cancellation immediately terminates the owned process scope.
    std::filesystem::path     readyFile;
    std::filesystem::path     stopFile;
    std::chrono::milliseconds startupTimeout{10000};
    std::chrono::milliseconds timeout{30000};
    std::chrono::milliseconds grace{1000};

    std::filesystem::path workingDirectory;
    // Unset inherits the environment. An engaged map replaces it.
    std::optional<std::map<std::string, std::string>> environment;
    bool                                              nullInput{};
    ProcessStream                                     standardOutput{ProcessStream::inherit};
    ProcessStream                                     standardError{ProcessStream::inherit};
    std::size_t                                       captureLimit{65536};
};

struct ProcessOutput {
    std::string     bytes;
    bool            truncated{};
    std::error_code error;
};

enum class ProcessExit { exited, signaled, launchFailed, startupTimeout, timedOut, forcedStop, supervisionFailed };

struct ProcessResult {
    ProcessExit                  exit{ProcessExit::supervisionFailed};
    unsigned long                status{};
    bool                         ready{};
    std::string                  diagnostic;
    std::vector<std::error_code> cleanupErrors;

    ProcessOutput standardOutput;
    ProcessOutput standardError;

    [[nodiscard]] bool success() const noexcept {
        return ready && exit == ProcessExit::exited && status == 0 && cleanupErrors.empty() && !standardOutput.error &&
               !standardError.error;
    }
};

// A single owner for one process scope. The worker enforces deadlines
// independently of the caller. Destruction requests stop and joins it.
class Process {
  public:
    // Return once the launch has succeeded or failed. A failure is in the result.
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
