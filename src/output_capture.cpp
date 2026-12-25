#include "gentest/output_capture.h"

#include "gentest/temporary_directory.h"
#include "output_capture_internal.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdlib>
#include <exception>
#include <fcntl.h>
#include <fmt/format.h>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <sys/stat.h>
#include <windows.h>
#else
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace gentest::detail {
namespace {

[[noreturn]] void descriptorError(const char *operation) { throw std::system_error(errno, std::generic_category(), operation); }

auto checkDescriptor(int fd, const char *operation) -> int {
    if (fd < 0)
        descriptorError(operation);
    return fd;
}

#ifdef _WIN32

[[noreturn]] void windowsError(const char *operation) {
    throw std::system_error(static_cast<int>(::GetLastError()), std::system_category(), operation);
}

auto nativeHandle(int fd) -> HANDLE { return reinterpret_cast<HANDLE>(::_get_osfhandle(fd)); }

auto standardHandle(DWORD slot) -> HANDLE {
    const auto handle = ::GetStdHandle(slot);
    if (handle == INVALID_HANDLE_VALUE)
        windowsError("get the standard output handle");
    return handle;
}

auto handleFlags(int fd) -> DWORD {
    DWORD flags = 0;
    if (!::GetHandleInformation(nativeHandle(fd), &flags))
        windowsError("inspect the output handle");
    return flags;
}

void setHandleInheritance(int fd, DWORD flags) {
    if (!::SetHandleInformation(nativeHandle(fd), HANDLE_FLAG_INHERIT, flags & HANDLE_FLAG_INHERIT))
        windowsError("set output handle inheritance");
}

auto fileDescriptor(std::FILE *file) -> int { return ::_fileno(file); }
void closeDescriptor(int fd) noexcept { (void)::_close(fd); }

auto openTemporaryFile(const std::filesystem::path &path) -> int {
    return ::_wopen(path.c_str(), _O_CREAT | _O_EXCL | _O_RDWR | _O_BINARY | _O_NOINHERIT, _S_IREAD | _S_IWRITE);
}

auto descriptorFile(int fd) -> std::FILE * { return ::_fdopen(fd, "r+b"); }
auto duplicateDescriptor(int fd) -> int { return ::_dup(fd); }
auto replaceDescriptor(int source, int destination) -> int { return ::_dup2(source, destination); }
auto writeDescriptor(int fd, const char *data, int size) -> int { return ::_write(fd, data, static_cast<unsigned int>(size)); }

#else

auto fileDescriptor(std::FILE *file) -> int { return ::fileno(file); }
void closeDescriptor(int fd) noexcept { (void)::close(fd); }

auto openTemporaryFile(const std::filesystem::path &path) -> int {
    return ::open(path.c_str(), O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0600);
}

auto descriptorFile(int fd) -> std::FILE * { return ::fdopen(fd, "r+b"); }
auto duplicateDescriptor(int fd) -> int { return ::fcntl(fd, F_DUPFD_CLOEXEC, 3); }

auto replaceDescriptor(int source, int destination) -> int {
    int result = -1;
    do {
        result = ::dup2(source, destination);
    } while (result == -1 && errno == EINTR);
    return result;
}

auto writeDescriptor(int fd, const char *data, int size) -> std::streamsize { return ::write(fd, data, static_cast<std::size_t>(size)); }

#endif

class Descriptor {
  public:
    explicit Descriptor(int fd) noexcept : fd_(fd) {}
    Descriptor(const Descriptor &)            = delete;
    Descriptor &operator=(const Descriptor &) = delete;
    ~Descriptor() {
        if (fd_ >= 0)
            closeDescriptor(fd_);
    }

    [[nodiscard]] auto get() const noexcept -> int { return fd_; }
    void               release() noexcept { fd_ = -1; }

  private:
    int fd_;
};

using CaptureFile = std::unique_ptr<std::FILE, decltype(&std::fclose)>;

auto openCaptureFile(const std::filesystem::path &path) -> CaptureFile {
    Descriptor  fd(checkDescriptor(openTemporaryFile(path), "open the capture file"));
    CaptureFile file(descriptorFile(fd.get()), &std::fclose);
    if (!file)
        descriptorError("open the capture stream");
    fd.release();
    return file;
}

auto readCapture(std::FILE *file) -> std::string {
    if (std::fseek(file, 0, SEEK_SET) != 0)
        descriptorError("rewind the capture file");

    std::string            output;
    std::array<char, 8192> buffer;
    do {
        const auto count = std::fread(buffer.data(), 1, buffer.size(), file);
        if (std::ferror(file) != 0)
            descriptorError("read the capture file");
        output.append(buffer.data(), count);
    } while (std::feof(file) == 0);
    return output;
}

bool flushOutput() noexcept {
    const auto flush = [](auto &stream) noexcept {
        try {
            return stream.flush().good();
        } catch (...) { return false; }
    };

    // C and C++ streams can have independent buffers.
    bool flushed = flush(std::cout);
    flushed &= flush(std::cerr);
    flushed &= flush(std::clog);
    flushed &= flush(std::wcout);
    flushed &= flush(std::wcerr);
    flushed &= flush(std::wclog);
    flushed &= std::fflush(stdout) == 0;
    flushed &= std::fflush(stderr) == 0;
    return flushed;
}

class SavedStream {
  public:
    explicit SavedStream(std::FILE *stream)
        : target_(checkDescriptor(fileDescriptor(stream), "find the standard output descriptor")),
#ifdef _WIN32
          slot_(stream == stdout ? STD_OUTPUT_HANDLE : STD_ERROR_HANDLE), original_handle_(standardHandle(slot_)),
          follows_descriptor_(original_handle_ == nativeHandle(target_)), flags_(handleFlags(target_)),
#else
          flags_(checkDescriptor(::fcntl(target_, F_GETFD), "inspect the output descriptor")),
#endif
          saved_(checkDescriptor(duplicateDescriptor(target_), "save the output descriptor")) {
#ifdef _WIN32
        setHandleInheritance(saved_.get(), 0);
#endif
    }

    [[nodiscard]] auto original() const noexcept -> int { return saved_.get(); }

    void redirect(int file) {
        checkDescriptor(replaceDescriptor(file, target_), "redirect output");
        redirected_ = true;
        configureTarget(false);
    }

    void restore() {
        if (!redirected_)
            return;
        checkDescriptor(replaceDescriptor(saved_.get(), target_), "restore output");
        configureTarget(true);
        redirected_ = false;
    }

  private:
    void configureTarget([[maybe_unused]] bool restoring) {
#ifdef _WIN32
        setHandleInheritance(target_, flags_);
        const auto handle = restoring && !follows_descriptor_ ? original_handle_ : nativeHandle(target_);
        if (!::SetStdHandle(slot_, handle))
            windowsError("set the standard output handle");
#else
        checkDescriptor(::fcntl(target_, F_SETFD, flags_), "set output descriptor flags");
#endif
    }

    int target_;
#ifdef _WIN32
    DWORD  slot_;
    HANDLE original_handle_;
    bool   follows_descriptor_;
    DWORD  flags_;
#else
    int flags_;
#endif
    Descriptor saved_;
    bool       redirected_ = false;
};

struct CaptureState {
    std::recursive_mutex scopes;
    std::mutex           console;
    int                  original_stdout = -1;
    std::atomic<int>     original_stderr = -1; // An exit handler can read it without the lock.
};

auto captureState() -> CaptureState & {
    static CaptureState state;
    return state;
}

class CaptureScope {
  public:
    explicit CaptureScope(CaptureState &state) : state_(state) {}
    ~CaptureScope() {
        if (active_) {
            (void)flushOutput();
            restore();
        }
    }

    void start(std::FILE *out, std::FILE *err) {
        const std::lock_guard lock(state_.console);
        try {
            stdout_.redirect(fileDescriptor(out));
            stderr_.redirect(fileDescriptor(err));
        } catch (...) {
            restoreStreams();
            throw;
        }

        outermost_ = state_.original_stdout < 0;
        if (outermost_) {
            state_.original_stdout = stdout_.original();
            state_.original_stderr = stderr_.original();
        }
        active_ = true;
    }

    void restore() noexcept {
        const std::lock_guard lock(state_.console);
        restoreStreams();
        if (outermost_) {
            state_.original_stdout = -1;
            state_.original_stderr = -1;
        }
        active_ = false;
    }

  private:
    void restoreStreams() noexcept {
        // Try both restorations even if one fails. A process with a broken
        // standard descriptor cannot reliably continue reporting its tests.
        bool restored = true;
        for (auto *stream : {&stderr_, &stdout_}) {
            try {
                stream->restore();
            } catch (...) { restored = false; }
        }
        if (!restored)
            std::terminate();
    }

    CaptureState &state_;
    SavedStream   stdout_{stdout};
    SavedStream   stderr_{stderr};
    bool          active_    = false;
    bool          outermost_ = false;
};

auto writeConsoleBytes(int fd, const char *data, std::streamsize size) -> std::streamsize {
    std::streamsize offset = 0;
    while (offset < size) {
        constexpr auto max_chunk = static_cast<std::streamsize>((std::numeric_limits<int>::max)());
        const auto     chunk     = static_cast<int>((std::min)(size - offset, max_chunk));
        const auto     written   = writeDescriptor(fd, data + offset, chunk);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            break;
        offset += written;
    }
    return offset;
}

class FrameworkConsoleBuffer final : public std::streambuf {
    auto xsputn(const char *data, std::streamsize size) -> std::streamsize override {
        auto                 &state = captureState();
        const std::lock_guard lock(state.console);
        if (state.original_stdout < 0) {
            auto *buffer = std::cout.rdbuf();
            return buffer ? buffer->sputn(data, size) : 0;
        }

        return writeConsoleBytes(state.original_stdout, data, size);
    }

    auto overflow(int_type value) -> int_type override {
        if (traits_type::eq_int_type(value, traits_type::eof()))
            return traits_type::not_eof(value);
        const auto byte = traits_type::to_char_type(value);
        return xsputn(&byte, 1) == 1 ? value : traits_type::eof();
    }

    auto sync() -> int override {
        auto                 &state = captureState();
        const std::lock_guard lock(state.console);
        if (state.original_stdout >= 0)
            return 0;
        auto *buffer = std::cout.rdbuf();
        return buffer ? buffer->pubsync() : -1;
    }
};

} // namespace

auto frameworkStdout() -> std::ostream & {
    static FrameworkConsoleBuffer buffer;
    static std::ostream           output(&buffer);
    return output;
}

// The caller holds the console lock, except in an exiting process that cannot get it.
static void writeStderrLine(const CaptureState &state, std::string_view message) {
    const int fd = state.original_stderr;
    if (fd < 0) {
        fmt::print(stderr, "{}\n", message);
        return;
    }

    const auto line = fmt::format("{}\n", message);
    (void)writeConsoleBytes(fd, line.data(), static_cast<std::streamsize>(line.size()));
}

void writeFrameworkStderrLine(std::string_view message) {
    auto                 &state = captureState();
    const std::lock_guard lock(state.console);
    writeStderrLine(state, message);
}

auto frameworkTerminalSize() -> std::pair<std::size_t, std::size_t> {
    auto                 &state = captureState();
    const std::lock_guard lock(state.console);
#ifdef _WIN32
    const auto                 handle = state.original_stdout < 0 ? ::GetStdHandle(STD_OUTPUT_HANDLE) : nativeHandle(state.original_stdout);
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (!::GetConsoleScreenBufferInfo(handle, &info))
        return {};
    return {static_cast<std::size_t>(info.srWindow.Bottom - info.srWindow.Top + 1),
            static_cast<std::size_t>(info.srWindow.Right - info.srWindow.Left + 1)};
#else
    const auto     fd = state.original_stdout < 0 ? fileDescriptor(stdout) : state.original_stdout;
    struct winsize size{};
    if (::ioctl(fd, TIOCGWINSZ, &size) != 0)
        return {};
    return {size.ws_row, size.ws_col};
#endif
}

void prepareFrameworkOutput() {
    (void)captureState();
    (void)frameworkStdout();
    prepareLogSinks();
}

[[noreturn]] void failProcessExit(std::string_view message, std::span<const std::string> details) noexcept {
    // Ending the process below skips the flush that a normal exit does.
    (void)flushOutput();

    // Never wait for this lock. This thread holds it if a signal handler interrupted a log call and exits, and another
    // thread can hold it in a blocked write.
    auto                  &state = captureState();
    const std::unique_lock lock(state.console, std::try_to_lock);
    try {
        writeStderrLine(state, message);
        for (const auto &detail : details)
            writeStderrLine(state, detail);
    } catch (...) { (void)std::fputs("gentest: fatal: the process exited during the test run.\n", stderr); }
    (void)std::fflush(stderr);

#ifdef _WIN32
    // A runtime DLL runs its exit handlers during process detach, where ExitProcess can deadlock.
    (void)::TerminateProcess(::GetCurrentProcess(), 1);
#endif
    std::_Exit(1);
}

auto captureOutput(std::FILE *caller_stdout, std::FILE *caller_stderr, void *callback, void (*invoke)(void *)) -> CapturedOutput {
    if (caller_stdout != stdout || caller_stderr != stderr)
        throw std::logic_error("capture_output requires the caller and Gentest to share standard streams");

    auto                  &state = captureState();
    const std::unique_lock lock(state.scopes, std::try_to_lock);
    if (!lock.owns_lock())
        throw std::logic_error("another thread is capturing stdout and stderr");
    if (!flushOutput())
        throw std::runtime_error("cannot flush stdout and stderr before capturing output");

    TemporaryDirectory directory;
    CaptureScope       scope(state);
    directory.setUp();
    const auto out = openCaptureFile(directory.path() / "stdout");
    const auto err = openCaptureFile(directory.path() / "stderr");

    scope.start(out.get(), err.get());
    invoke(callback);
    if (!flushOutput())
        throw std::runtime_error("cannot flush captured stdout and stderr");
    scope.restore();

    return CapturedOutput{.stdout_text = readCapture(out.get()), .stderr_text = readCapture(err.get())};
}

} // namespace gentest::detail
