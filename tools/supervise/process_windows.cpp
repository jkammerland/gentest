#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "process.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>
#include <windows.h>

namespace gentest::supervisor {
namespace {

void check(DWORD error, const char *operation) {
    if (error != ERROR_SUCCESS)
        throw std::system_error(static_cast<int>(error), std::system_category(), operation);
}

class Handle {
  public:
    Handle(HANDLE value, const char *operation) : value_(value) {
        if (value == nullptr || value == INVALID_HANDLE_VALUE)
            check(GetLastError(), operation);
    }
    ~Handle() { close(); }
    void close() noexcept {
        if (value_)
            CloseHandle(std::exchange(value_, nullptr));
    }
    Handle(const Handle &)            = delete;
    Handle &operator=(const Handle &) = delete;

    auto get() const -> HANDLE { return value_; }

  private:
    HANDLE value_;
};

auto wide(std::string_view argument) -> std::wstring {
    if (argument.empty())
        return {};
    if (argument.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        throw std::length_error("supervised command argument is too long");

    const auto length = static_cast<int>(argument.size());
    const int  count  = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, argument.data(), length, nullptr, 0);
    if (count == 0)
        check(GetLastError(), "decode UTF-8 child argument");
    std::wstring result(count, L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, argument.data(), length, result.data(), count) == 0)
        check(GetLastError(), "decode UTF-8 child argument");
    return result;
}

// The C runtime treats backslashes specially before a quote. Double each
// such run, including the one before the closing delimiter.
void appendArgument(std::wstring &line, std::wstring_view argument) {
    line += L" \"";
    std::size_t slashes = 0;
    for (const wchar_t ch : argument) {
        if (ch == L'\\') {
            ++slashes;
            continue;
        }
        line.append(ch == L'"' ? 2 * slashes + 1 : slashes, L'\\');
        line.push_back(ch);
        slashes = 0;
    }
    line.append(2 * slashes, L'\\');
    line.push_back(L'"');
}

auto duplicateForChild(HANDLE source) -> Handle {
    HANDLE duplicate{};
    if (!DuplicateHandle(GetCurrentProcess(), source, GetCurrentProcess(), &duplicate, 0, TRUE, DUPLICATE_SAME_ACCESS))
        check(GetLastError(), "duplicate child standard handle");
    return Handle(duplicate, "duplicate child standard handle");
}

auto childStdio(HANDLE source, DWORD access, SECURITY_ATTRIBUTES &attributes) -> Handle {
    if (source == nullptr || source == INVALID_HANDLE_VALUE) {
        return Handle(CreateFileW(L"NUL", access, FILE_SHARE_READ | FILE_SHARE_WRITE, &attributes, OPEN_EXISTING, 0, nullptr),
                      "open child null device");
    }
    return duplicateForChild(source);
}

auto childStdout(const std::filesystem::path &output, SECURITY_ATTRIBUTES &attributes) -> Handle {
    // Use separate returns so MSVC constructs the owning handle directly.
    if (output.empty())
        return childStdio(GetStdHandle(STD_OUTPUT_HANDLE), GENERIC_WRITE, attributes);

    return Handle(CreateFileW(output.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &attributes,
                              CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr),
                  "create child output file");
}

class OutputPipe {
  public:
    OutputPipe()                              = default;
    OutputPipe(const OutputPipe &)            = delete;
    OutputPipe &operator=(const OutputPipe &) = delete;
    ~OutputPipe() {
        if (reader_)
            CloseHandle(reader_);
    }

    auto configure(ProcessStream policy, DWORD stream, ProcessOutput &output, std::size_t limit, SECURITY_ATTRIBUTES &attributes)
        -> Handle {
        if (policy != ProcessStream::capture)
            return childStdio(policy == ProcessStream::inherit ? GetStdHandle(stream) : nullptr, GENERIC_WRITE, attributes);

        capture_ = {.output = &output, .limit = limit};
        HANDLE writer{};
        // The reader polls, so the buffer limits how much the child can write
        // between two polls. The default is one page. The final drain has to
        // be able to empty it.
        if (!CreatePipe(&reader_, &writer, nullptr, 512 * 1024))
            check(GetLastError(), "create child capture pipe");
        const Handle original(writer, "open capture writer");
        return duplicateForChild(original.get());
    }

    // Return whether the batch ended before the buffered output did.
    bool drain(bool final) {
        if (!reader_ || capture_.output->error)
            return false;
        std::array<char, 8192> bytes{};
        for (int i = 0; i < (final ? 128 : 8); ++i) {
            DWORD available{}, count{};
            if (!PeekNamedPipe(reader_, nullptr, 0, nullptr, &available, nullptr)) {
                recordError(GetLastError());
                return false;
            }
            if (!available)
                return false;
            // We own the sole reader. Never request more than is already buffered.
            if (!ReadFile(reader_, bytes.data(), std::min<DWORD>(available, static_cast<DWORD>(bytes.size())), &count, nullptr)) {
                recordError(GetLastError());
                return false;
            }
            capture_.append(bytes.data(), count);
        }
        if (final)
            capture_.output->truncated = true;
        return true;
    }

  private:
    void recordError(DWORD error) {
        if (error != ERROR_BROKEN_PIPE)
            capture_.output->error = std::error_code(static_cast<int>(error), std::system_category());
    }
    Capture capture_;
    HANDLE  reader_{};
};

auto makeEnvironment(const Owner *owner) -> std::wstring {
    if (!owner || !owner->options.environment)
        return {};
    const auto less = [](const std::wstring &a, const std::wstring &b) {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    };
    std::map<std::wstring, std::wstring, decltype(less)> sorted;
    for (const auto &[key, value] : *owner->options.environment)
        if (!sorted.emplace(wide(key), wide(value)).second)
            throw std::invalid_argument("duplicate case-insensitive process environment name");
    std::wstring block;
    for (const auto &[key, value] : sorted) {
        block += key + L"=" + value;
        block.push_back(L'\0');
    }
    // std::wstring supplies the final null, including for an empty environment.
    if (block.empty())
        block.push_back(L'\0');
    return block;
}

class StartupAttributes {
  public:
    StartupAttributes() {
        SIZE_T bytes = 0;
        InitializeProcThreadAttributeList(nullptr, 2, 0, &bytes);
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER)
            check(GetLastError(), "size child startup attributes");
        storage_.resize((bytes + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
        list_ = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage_.data());
        if (!InitializeProcThreadAttributeList(list_, 2, 0, &bytes))
            check(GetLastError(), "initialize child startup attributes");
    }
    ~StartupAttributes() { DeleteProcThreadAttributeList(list_); }
    StartupAttributes(const StartupAttributes &)            = delete;
    StartupAttributes &operator=(const StartupAttributes &) = delete;

    auto get() const -> LPPROC_THREAD_ATTRIBUTE_LIST { return list_; }

  private:
    std::vector<std::max_align_t> storage_;
    LPPROC_THREAD_ATTRIBUTE_LIST  list_{};
};

class ChildJob {
  public:
    explicit ChildJob(Owner *owner) : owner_(owner), job_(CreateJobObjectW(nullptr, nullptr), "create supervised process job") {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job_.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
            check(GetLastError(), "configure supervised process job");
    }
    ~ChildJob() { stop(); }
    ChildJob(const ChildJob &)            = delete;
    ChildJob &operator=(const ChildJob &) = delete;

    auto get() const -> HANDLE { return job_.get(); }

    // Descendants may still hold output and marker files after the selected
    // process exits. Allow the caller to read and remove them after cleanup.
    auto stop() noexcept -> DWORD {
        const auto error = terminate();
        if (error && owner_) {
            owner_->cleanupErrors.emplace_back(static_cast<int>(error), std::system_category());
            return ERROR_SUCCESS;
        }
        return error;
    }

  private:
    auto terminate() noexcept -> DWORD {
        if (stopped_)
            return ERROR_SUCCESS;
        stopped_ = true;
        if (!TerminateJobObject(job_.get(), 1))
            return GetLastError();

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        for (;;) {
            JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};
            if (!QueryInformationJobObject(job_.get(), JobObjectBasicAccountingInformation, &accounting, sizeof(accounting), nullptr))
                return GetLastError();
            if (accounting.ActiveProcesses == 0)
                return ERROR_SUCCESS;
            if (std::chrono::steady_clock::now() >= deadline)
                return ERROR_TIMEOUT;
            Sleep(1);
        }
    }

    Owner *owner_;
    Handle job_;
    bool   stopped_ = false;
};

} // namespace

auto runChild(const std::vector<std::string> &command, const std::filesystem::path &output, const ChildDeadline &nextDeadline,
              std::chrono::milliseconds pollInterval, Owner *owner) -> ChildResult {
    if (command.empty() || command.front().empty())
        throw std::invalid_argument("empty supervised command");

    const auto executable = wide(command.front());
    if (executable.find(L'"') != std::wstring::npos)
        throw std::invalid_argument("invalid executable name in supervised command");
    std::wstring line = L"\"" + executable + L"\"";
    for (std::size_t i = 1; i < command.size(); ++i)
        appendArgument(line, wide(command[i]));

    SECURITY_ATTRIBUTES inheritance{.nLength = sizeof(SECURITY_ATTRIBUTES), .lpSecurityDescriptor = nullptr, .bInheritHandle = TRUE};
    OutputPipe          stdoutPipe, stderrPipe;
    Handle     input = childStdio(owner && owner->options.nullInput ? nullptr : GetStdHandle(STD_INPUT_HANDLE), GENERIC_READ, inheritance);
    const auto openOut = [&]() -> Handle {
        if (!owner)
            return childStdout(output, inheritance);
        return stdoutPipe.configure(owner->options.standardOutput, STD_OUTPUT_HANDLE, owner->result.standardOutput,
                                    owner->options.captureLimit, inheritance);
    };
    Handle     out       = openOut();
    const auto openError = [&]() -> Handle {
        if (!owner)
            return childStdio(output.empty() ? GetStdHandle(STD_ERROR_HANDLE) : out.get(), GENERIC_WRITE, inheritance);
        return stderrPipe.configure(owner->options.standardError, STD_ERROR_HANDLE, owner->result.standardError,
                                    owner->options.captureLimit, inheritance);
    };
    Handle      error       = openError();
    auto        environment = makeEnvironment(owner);
    const auto *directory   = owner && !owner->options.workingDirectory.empty() ? owner->options.workingDirectory.c_str() : nullptr;

    // Associate the process with the job at creation. If the supervisor itself
    // is killed, closing its private job handle terminates the entire tree.
    ChildJob              job(owner);
    HANDLE                jobHandle = job.get();
    std::array<HANDLE, 3> handles{input.get(), out.get(), error.get()};
    StartupAttributes     attributes;
    if (!UpdateProcThreadAttribute(attributes.get(), 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &jobHandle, sizeof(jobHandle), nullptr, nullptr))
        check(GetLastError(), "assign supervised process job at launch");
    if (!UpdateProcThreadAttribute(attributes.get(), 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(), sizeof(handles), nullptr,
                                   nullptr))
        check(GetLastError(), "restrict inherited child handles");

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb         = sizeof(startup);
    startup.StartupInfo.dwFlags    = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput  = input.get();
    startup.StartupInfo.hStdOutput = out.get();
    startup.StartupInfo.hStdError  = error.get();
    startup.lpAttributeList        = attributes.get();

    // A bare command uses the system executable search. Explicit paths are
    // passed separately so spaces are unambiguous to CreateProcessW.
    const wchar_t      *application = executable.find_first_of(L"\\/:") == std::wstring::npos ? nullptr : executable.c_str();
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(application, line.data(), nullptr, nullptr, TRUE,
                        EXTENDED_STARTUPINFO_PRESENT | CREATE_NEW_PROCESS_GROUP | CREATE_UNICODE_ENVIRONMENT,
                        environment.empty() ? nullptr : environment.data(), directory, &startup.StartupInfo, &child))
        check(GetLastError(), "launch supervised command");
    // Release inheritable duplicates as soon as the child owns its copies.
    input.close();
    out.close();
    error.close();
    const Handle process(child.hProcess, "open supervised process"), thread(child.hThread, "open supervised thread");

    if (owner)
        owner->launched();
    bool       buffered = false;
    const auto poll     = [&](Clock::duration delay) {
        // WaitForSingleObject accepts whole milliseconds. Round down so a
        // fractional remainder cannot extend the requested wait.
        using Milliseconds = std::chrono::milliseconds;
        const auto waitMs =
            buffered ? Milliseconds::zero() : std::min(std::chrono::duration_cast<Milliseconds>(delay), Milliseconds{INFINITE - 1});
        const DWORD wait = WaitForSingleObject(process.get(), static_cast<DWORD>(waitMs.count()));
        if (wait == WAIT_OBJECT_0)
            return true;
        if (wait != WAIT_TIMEOUT)
            check(GetLastError(), "wait for supervised command");

        // Drain both streams before deciding whether to wait again.
        buffered = stdoutPipe.drain(false);
        buffered = stderrPipe.drain(false) || buffered;
        return false;
    };

    const bool exited = waitForExit(nextDeadline, pollInterval, poll);
    DWORD      status{};
    if (exited && !GetExitCodeProcess(process.get(), &status))
        check(GetLastError(), "get supervised process exit code");
    check(job.stop(), exited ? "clean up supervised process job" : "terminate timed-out process job");
    stdoutPipe.drain(true);
    stderrPipe.drain(true);
    return {.exit = exited ? ChildExit::exited : ChildExit::timedOut, .status = status};
}

} // namespace gentest::supervisor
