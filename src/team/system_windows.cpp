#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "system.h"

#include <algorithm>
#include <array>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fmt/format.h>
#include <limits>
#include <system_error>
#include <utility>
#include <windows.h>
#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

namespace gentest::detail::team {
namespace {

const std::wstring wide_mode_variable(mode_variable, mode_variable + std::string_view(mode_variable).size());

// "GTCR" and "GTST". No program that ends by itself uses these codes by accident.
constexpr DWORD crash_code   = 0x47544352;
constexpr DWORD stopped_code = 0x47545354;
constexpr DWORD pipe_buffer  = 65536;

[[noreturn]] void raise(DWORD error, const char *operation) {
    throw std::system_error(static_cast<int>(error), std::system_category(), operation);
}

void check(BOOL result, const char *operation) {
    if (!result)
        raise(::GetLastError(), operation);
}

class OwnedHandle {
  public:
    OwnedHandle() = default;
    OwnedHandle(HANDLE value, const char *operation) : value_(value) {
        if (value == nullptr || value == INVALID_HANDLE_VALUE)
            raise(::GetLastError(), operation);
    }
    OwnedHandle(OwnedHandle &&other) noexcept : value_(std::exchange(other.value_, nullptr)) {}
    OwnedHandle &operator=(OwnedHandle &&other) noexcept {
        std::swap(value_, other.value_);
        return *this;
    }
    ~OwnedHandle() {
        if (value_)
            ::CloseHandle(value_);
    }

    [[nodiscard]] auto get() const -> HANDLE { return value_; }
    [[nodiscard]] auto release() -> HANDLE { return std::exchange(value_, nullptr); }

  private:
    HANDLE value_ = nullptr;
};

auto toHandle(Stream::Native native) -> HANDLE { return reinterpret_cast<HANDLE>(native); }
auto toNative(HANDLE handle) -> Stream::Native { return reinterpret_cast<Stream::Native>(handle); }

// For a wait: whole milliseconds, never early.
auto waitTime(Clock::time_point deadline) -> DWORD {
    if (deadline == Clock::time_point::max())
        return INFINITE;
    const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
    return static_cast<DWORD>(std::clamp<std::chrono::milliseconds::rep>(left, 0, INFINITE - 1));
}

struct Channel {
    Stream      ours;
    OwnedHandle theirs; // Can be inherited.
};

// A named pipe with one client, which is connected here. An anonymous pipe can't wait with a deadline.
auto makeChannel() -> Channel {
    const auto     token = newToken();
    const auto     name  = L"\\\\.\\pipe\\gentest-" + std::wstring(token.begin(), token.end());
    constexpr auto open  = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE;
    constexpr auto mode  = PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS;
    OwnedHandle    ours(::CreateNamedPipeW(name.c_str(), open, mode, 1, pipe_buffer, pipe_buffer, 0, nullptr), "create a team's channel");

    SECURITY_ATTRIBUTES inherited{.nLength = sizeof(SECURITY_ATTRIBUTES), .lpSecurityDescriptor = nullptr, .bInheritHandle = TRUE};
    Channel             channel;
    channel.theirs =
        OwnedHandle(::CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, &inherited, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr),
                    "connect a team's channel");
    channel.ours = Stream(toNative(ours.release()));
    return channel;
}

// Everything in a job ends with it, whatever happens to the process that owns it.
auto makeJob() -> OwnedHandle {
    OwnedHandle                          job(::CreateJobObjectW(nullptr, nullptr), "create a team's job");
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    check(::SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)), "configure a team's job");
    return job;
}

auto jobIsEmpty(const OwnedHandle &job) -> bool {
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION counts{};
    return ::QueryInformationJobObject(job.get(), JobObjectBasicAccountingInformation, &counts, sizeof(counts), nullptr) &&
           counts.ActiveProcesses == 0;
}

auto programPath() -> std::wstring {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        const auto size = ::GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        check(size != 0, "find the running program");
        if (size < path.size()) {
            path.resize(size);
            return path;
        }
        path.resize(path.size() * 2);
    }
}

// This process's environment with another value for the private mode.
auto makeEnvironment(const std::wstring &entry) -> std::wstring {
    const std::wstring prefix = wide_mode_variable + L"=";
    std::wstring       block;
    wchar_t           *all = ::GetEnvironmentStringsW();
    check(all != nullptr, "read the environment");
    for (const wchar_t *variable = all; *variable != L'\0'; variable += std::wcslen(variable) + 1) {
        const std::wstring_view text(variable);
        if (text.substr(0, prefix.size()) != prefix)
            block.append(text).push_back(L'\0');
    }
    ::FreeEnvironmentStringsW(all);
    block.append(entry).push_back(L'\0');
    return block;
}

// A copy that can be inherited, or the null device if this process has no such stream.
auto standardHandle(DWORD stream) -> OwnedHandle {
    SECURITY_ATTRIBUTES inherited{.nLength = sizeof(SECURITY_ATTRIBUTES), .lpSecurityDescriptor = nullptr, .bInheritHandle = TRUE};
    const HANDLE        source = stream == STD_INPUT_HANDLE ? nullptr : ::GetStdHandle(stream);
    HANDLE              copy   = nullptr;
    if (source != nullptr && source != INVALID_HANDLE_VALUE &&
        ::DuplicateHandle(::GetCurrentProcess(), source, ::GetCurrentProcess(), &copy, 0, TRUE, DUPLICATE_SAME_ACCESS))
        return {copy, "copy a standard stream"};
    const DWORD access = stream == STD_INPUT_HANDLE ? GENERIC_READ : GENERIC_WRITE;
    return {::CreateFileW(L"NUL", access, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherited, OPEN_EXISTING, 0, nullptr),
            "open the null device"};
}

class StartAttributes {
  public:
    StartAttributes() {
        SIZE_T size = 0;
        (void)::InitializeProcThreadAttributeList(nullptr, 2, 0, &size);
        storage_.resize(size / sizeof(std::max_align_t) + 1);
        check(::InitializeProcThreadAttributeList(get(), 2, 0, &size), "prepare a team's process");
    }
    ~StartAttributes() { ::DeleteProcThreadAttributeList(get()); }
    StartAttributes(const StartAttributes &)            = delete;
    StartAttributes &operator=(const StartAttributes &) = delete;

    // The values must outlive this object.
    template <std::size_t N> void set(DWORD_PTR attribute, std::array<HANDLE, N> &values) {
        check(::UpdateProcThreadAttribute(get(), 0, attribute, values.data(), sizeof(values), nullptr, nullptr),
              "prepare a team's process");
    }
    auto get() -> LPPROC_THREAD_ATTRIBUTE_LIST { return reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage_.data()); }

  private:
    std::vector<std::max_align_t> storage_;
};

struct Started {
    OwnedHandle process;
    Stream      stream;
};

// Start this program again. It is in the job from its first instruction on.
auto start(std::string_view mode, const OwnedHandle &job) -> Started {
    auto       channel = makeChannel();
    const auto token   = newToken();
    const auto value   = fmt::format("{}:{}:{}", mode, token, toNative(channel.theirs.get()));
    auto       block   = makeEnvironment(wide_mode_variable + L"=" + std::wstring(value.begin(), value.end()));

    const auto            input  = standardHandle(STD_INPUT_HANDLE);
    const auto            output = standardHandle(STD_OUTPUT_HANDLE);
    const auto            error  = standardHandle(STD_ERROR_HANDLE);
    std::array<HANDLE, 1> jobs{job.get()};
    std::array<HANDLE, 4> handles{channel.theirs.get(), input.get(), output.get(), error.get()};
    StartAttributes       attributes;
    attributes.set(PROC_THREAD_ATTRIBUTE_JOB_LIST, jobs);
    attributes.set(PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles);

    STARTUPINFOEXW info{};
    info.StartupInfo.cb         = sizeof(info);
    info.StartupInfo.dwFlags    = STARTF_USESTDHANDLES;
    info.StartupInfo.hStdInput  = input.get();
    info.StartupInfo.hStdOutput = output.get();
    info.StartupInfo.hStdError  = error.get();
    info.lpAttributeList        = attributes.get();

    // The arguments that this program was started with, for a main() that reads them before it runs the tests.
    std::wstring        line = ::GetCommandLineW();
    PROCESS_INFORMATION process{};
    check(::CreateProcessW(programPath().c_str(), line.data(), nullptr, nullptr, TRUE,
                           EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT, block.data(), nullptr, &info.StartupInfo, &process),
          "start this program again");
    ::CloseHandle(process.hThread);

    Started started{.process = OwnedHandle(process.hProcess, "start this program again"), .stream = std::move(channel.ours)};
    // The channel holds it until the program is ready to read.
    (void)started.stream.write(frame(Message{.op = Op::greeting, .text = token}), Clock::time_point::max());
    return started;
}

// One read or write that may take its time.
struct Request {
    OVERLAPPED  overlapped{};
    OwnedHandle done{::CreateEventW(nullptr, TRUE, FALSE, nullptr), "wait for a team's channel"};
    Request() { overlapped.hEvent = done.get(); }

    enum class Result : std::uint8_t { done, failed, timeout };
    // The buffer must stay until the system is finished with it, so this always waits for that.
    auto finish(HANDLE handle, BOOL started, DWORD &count, Clock::time_point deadline) -> Result {
        if (!started && ::GetLastError() != ERROR_IO_PENDING)
            return Result::failed;
        const bool late = ::WaitForSingleObject(done.get(), waitTime(deadline)) != WAIT_OBJECT_0;
        if (late)
            (void)::CancelIoEx(handle, &overlapped);
        if (::GetOverlappedResult(handle, &overlapped, &count, TRUE))
            return Result::done;
        return late && ::GetLastError() == ERROR_OPERATION_ABORTED ? Result::timeout : Result::failed;
    }
};

auto statusName(DWORD code) -> std::string_view {
    switch (code) {
    case 0x80000003: return "breakpoint";
    case 0xC0000005: return "access violation";
    case 0xC0000017: return "out of memory";
    case 0xC000001D: return "illegal instruction";
    case 0xC0000094: return "integer division by zero";
    case 0xC00000FD: return "stack overflow";
    case 0xC0000135: return "a DLL was not found";
    case 0xC000013A: return "interrupted";
    case 0xC0000142: return "a DLL could not start";
    case 0xC0000374: return "heap corruption";
    case 0xC0000409: return "fail fast";
    case 0xE06D7363: return "C++ exception";
    default: return "";
    }
}

} // namespace

auto ProcessEnd::plannedCrash() const -> bool { return kind == Kind::exited && code == crash_code; }
auto ProcessEnd::stopped() const -> bool { return kind == Kind::exited && code == stopped_code; }

auto ProcessEnd::describe() const -> std::string {
    if (kind == Kind::unknown)
        return "ended, but the system didn't say how";
    if (const auto name = statusName(code); !name.empty())
        return fmt::format("ended with status 0x{:08X} ({})", code, name);
    // exit() can take a small negative number. Other large codes come from the system, which documents them like this.
    if (code >= 0x80000000U && code < 0xFFFF0000U)
        return fmt::format("ended with status 0x{:08X}", code);
    return fmt::format("exited with status {}", static_cast<std::int32_t>(code));
}

void Stream::close() {
    if (native_ != none)
        ::CloseHandle(toHandle(release()));
}

auto Stream::write(std::span<const std::byte> bytes, Clock::time_point deadline) const -> bool {
    const HANDLE handle = toHandle(native_);
    Request      request;
    while (!bytes.empty()) {
        const auto size  = static_cast<DWORD>(std::min<std::size_t>(bytes.size(), pipe_buffer));
        DWORD      count = 0;
        const BOOL begun = ::WriteFile(handle, bytes.data(), size, nullptr, &request.overlapped);
        if (request.finish(handle, begun, count, deadline) != Request::Result::done)
            return false;
        bytes = bytes.subspan(count);
    }
    return true;
}

auto Stream::read(FrameBuffer &into, Clock::time_point deadline) const -> Read {
    const HANDLE           handle = toHandle(native_);
    std::vector<std::byte> bytes(pipe_buffer);
    Request                request;
    DWORD                  count = 0;
    const BOOL             begun = ::ReadFile(handle, bytes.data(), pipe_buffer, nullptr, &request.overlapped);
    switch (request.finish(handle, begun, count, deadline)) {
    case Request::Result::done: into.append(std::span(bytes).first(count)); return Read::data;
    case Request::Result::timeout: return Read::timeout;
    case Request::Result::failed: break;
    }
    return Read::closed;
}

auto programIdentity() -> std::string {
    // What the linker wrote into this image differs after every change to the program.
    const auto *base   = reinterpret_cast<const std::byte *>(::GetModuleHandleW(nullptr));
    const auto *dos    = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
    const auto *header = reinterpret_cast<const IMAGE_NT_HEADERS *>(base + dos->e_lfanew);
    const auto &image  = header->OptionalHeader;
    auto        text   = fmt::format("{:08x}-{:x}-{:x}-{:x}-{:x}", header->FileHeader.TimeDateStamp, image.CheckSum, image.SizeOfImage,
                                     image.SizeOfCode, image.AddressOfEntryPoint);

    // The identifier of its debug information, if it has any.
    const auto &debug   = image.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
    const auto *entries = reinterpret_cast<const IMAGE_DEBUG_DIRECTORY *>(base + debug.VirtualAddress);
    for (DWORD i = 0; debug.VirtualAddress != 0 && i < debug.Size / sizeof(IMAGE_DEBUG_DIRECTORY); ++i) {
        if (entries[i].Type != IMAGE_DEBUG_TYPE_CODEVIEW || entries[i].AddressOfRawData == 0 || entries[i].SizeOfData < 24)
            continue;
        for (const auto byte : std::span(base + entries[i].AddressOfRawData, 24))
            text += fmt::format("{:02x}", std::to_integer<unsigned>(byte));
    }
    return text;
}

namespace {

// Ends at once, with this status even if the process is already exiting. abort() would lose it there.
[[noreturn]] void endAborted() {
    for (;;)
        ::TerminateProcess(::GetCurrentProcess(), 3);
}

#if defined(_MSC_VER) && defined(_DEBUG)
// Of the debug runtime, for a failed _ASSERTE or an index out of range. Replaces only the dialog.
auto __cdecl onDebugReport(int kind, char *text, int *result) -> int {
    const bool dialog = (::_CrtSetReportMode(kind, _CRTDBG_REPORT_MODE) & _CRTDBG_MODE_WNDW) != 0;
    if (kind == _CRT_WARN || !dialog || ::IsDebuggerPresent())
        return FALSE;
    if (const auto own = ::_CrtGetReportHook(); own && own(kind, text, result))
        return TRUE;
    (void)std::fputs(text, stderr);
    (void)std::fputs("\n", stderr);
    (void)std::fflush(stderr);
    endAborted();
}
#endif

void (*previous_abort)(int) = SIG_DFL; // Of main(), such as a crash reporter.

void onAbort(int) {
    // Another abort() in here must not lose the status either.
    (void)std::signal(SIGABRT, [](int) { endAborted(); });
    if (previous_abort != SIG_DFL && previous_abort != SIG_IGN && previous_abort != SIG_ERR)
        previous_abort(SIGABRT);
    flushOutput();
    (void)std::fflush(nullptr);
    endAborted();
}

// A crash must end the process, not open a dialog that nobody closes.
void endWithoutDialogs() {
    ::SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    previous_abort = std::signal(SIGABRT, &onAbort);
#if defined(_MSC_VER)
    (void)::_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    (void)::_set_error_mode(_OUT_TO_STDERR);
#if defined(_DEBUG)
    (void)::_CrtSetReportHook2(_CRT_RPTHOOK_INSTALL, &onDebugReport);
#endif
#endif
}

} // namespace

auto readPrivateMode() -> std::optional<PrivateMode> {
    std::array<char, 256> value{};
    ::SetLastError(ERROR_SUCCESS);
    const auto size = ::GetEnvironmentVariableA(mode_variable, value.data(), static_cast<DWORD>(value.size()));
    if (size == 0 && ::GetLastError() == ERROR_ENVVAR_NOT_FOUND)
        return {};
    // Nothing that this process starts may take part. The C runtime has a copy of its own.
    (void)::_putenv_s(mode_variable, "");
    (void)::SetEnvironmentVariableA(mode_variable, nullptr);

    const std::string text(value.data(), std::min<std::size_t>(size, value.size()));
    const auto        first = text.find(':');
    const auto        last  = text.rfind(':');
    PrivateMode       found{.mode = text.substr(0, first)};
    HANDLE            handle = nullptr;
    if (first != std::string::npos && last > first) {
        found.token = text.substr(first + 1, last - first - 1);
        handle      = reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(std::strtoull(text.c_str() + last + 1, nullptr, 10)));
    }
    if (found.mode != "supervisor" && found.mode != "member") {
        (void)std::fprintf(stderr, "gentest: %s is private to gentest::Team. Remove it from the environment\n", mode_variable);
        std::_Exit(1);
    }
    if (handle == nullptr || ::GetFileType(handle) != FILE_TYPE_PIPE) {
        (void)std::fprintf(stderr,
                           "gentest: this program has no handle that a gentest::Team opened. main() must not close handles that it didn't "
                           "open. If no team started this program, remove %s from the environment\n",
                           mode_variable);
        std::_Exit(1);
    }
    (void)::SetHandleInformation(handle, HANDLE_FLAG_INHERIT, 0);
    found.stream = Stream(toNative(handle));

    endWithoutDialogs();
    return found;
}

auto processId() -> std::int64_t { return static_cast<std::int64_t>(::GetCurrentProcessId()); }

void saveCoverage() {}

void endNow(int status) {
    flushOutput();
    (void)std::fflush(nullptr);
    // _Exit() would still run the destructors of every DLL.
    for (;;)
        ::TerminateProcess(::GetCurrentProcess(), static_cast<UINT>(status));
}

void endAsCrash() {
    for (;;)
        ::TerminateProcess(::GetCurrentProcess(), crash_code);
}

struct SupervisorProcess::Impl {
    OwnedHandle               job = makeJob();
    OwnedHandle               process;
    std::optional<ProcessEnd> end;
};

SupervisorProcess::SupervisorProcess(std::string_view mode) : impl_(std::make_unique<Impl>()) {
    auto started   = start(mode, impl_->job);
    impl_->process = std::move(started.process);
    stream_        = std::move(started.stream);
}
SupervisorProcess::~SupervisorProcess() { (void)stop(false); }

auto SupervisorProcess::ended() -> bool { return ::WaitForSingleObject(impl_->process.get(), 0) == WAIT_OBJECT_0; }

auto SupervisorProcess::end() const -> const std::optional<ProcessEnd> & { return impl_->end; }

auto SupervisorProcess::stop(bool) -> bool {
    DWORD code = 0;
    if (!impl_->end && ended() && ::GetExitCodeProcess(impl_->process.get(), &code))
        impl_->end = ProcessEnd{.kind = ProcessEnd::Kind::exited, .code = code};
    (void)::TerminateJobObject(impl_->job.get(), stopped_code);
    const auto limit = Clock::now() + cleanup_time;
    while (!jobIsEmpty(impl_->job)) {
        if (Clock::now() >= limit)
            return false;
        ::Sleep(1);
    }
    return true;
}

struct Hub::Impl {
    // Of a completed operation, which the port reports with the number of its peer.
    enum class Kind : std::uint8_t { read, write, ended };
    struct Operation {
        OVERLAPPED overlapped{};
        Kind       kind{};
        bool       active = false;
    };

    // The system keeps addresses of these until the supervisor is gone.
    struct Peer {
        std::size_t            index = 0;
        Hub::Impl             *hub   = nullptr;
        Stream                 stream;
        OwnedHandle            process;
        HANDLE                 watch = nullptr;
        Operation              reading{.kind = Kind::read};
        Operation              writing{.kind = Kind::write};
        Operation              ending{.kind = Kind::ended};
        std::vector<std::byte> incoming = std::vector<std::byte>(pipe_buffer);
        Bytes                  current; // What is being written.
        Outbox                 outgoing;
        bool                   running = false; // Until its end was reported.
        bool                   gone    = false;
    };

    OwnedHandle                        port{::CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1), "watch a team's channels"};
    OwnedHandle                        job = makeJob();
    std::vector<std::unique_ptr<Peer>> peers;

    auto add(Stream stream, OwnedHandle process) -> std::size_t {
        auto &peer   = *peers.emplace_back(std::make_unique<Peer>());
        peer.index   = peers.size() - 1;
        peer.hub     = this;
        peer.stream  = std::move(stream);
        peer.process = std::move(process);
        check(::CreateIoCompletionPort(toHandle(peer.stream.native()), port.get(), peer.index, 0) != nullptr, "watch a team's channel");
        if (peer.process.get()) {
            peer.running = true;
            check(::RegisterWaitForSingleObject(&peer.watch, peer.process.get(), &onEnd, &peer, INFINITE, WT_EXECUTEONLYONCE),
                  "watch a team's process");
        }
        return peer.index;
    }

    static void CALLBACK onEnd(void *context, BOOLEAN) {
        auto &peer = *static_cast<Peer *>(context);
        (void)::PostQueuedCompletionStatus(peer.hub->port.get(), 0, peer.index, &peer.ending.overlapped);
    }

    // Keep one read going for each peer.
    void read(Peer &peer, std::vector<Event> &events) {
        if (peer.reading.active || peer.stream.native() == Stream::none)
            return;
        peer.reading.overlapped = {};
        peer.reading.active     = true;
        if (!::ReadFile(toHandle(peer.stream.native()), peer.incoming.data(), pipe_buffer, nullptr, &peer.reading.overlapped) &&
            ::GetLastError() != ERROR_IO_PENDING) {
            peer.reading.active = false;
            closed(peer, events);
        }
    }

    void write(Peer &peer) {
        if (peer.writing.active)
            return;
        if (peer.stream.native() == Stream::none)
            peer.outgoing.clear();
        if (peer.outgoing.empty())
            return;
        const auto bytes = peer.outgoing.front(pipe_buffer);
        peer.current.assign(bytes.begin(), bytes.end());
        peer.outgoing.remove(bytes.size());
        peer.writing.overlapped = {};
        peer.writing.active     = true;
        if (!::WriteFile(toHandle(peer.stream.native()), peer.current.data(), static_cast<DWORD>(peer.current.size()), nullptr,
                         &peer.writing.overlapped) &&
            ::GetLastError() != ERROR_IO_PENDING) {
            // The other end is gone. Its own events tell how.
            peer.writing.active = false;
            peer.outgoing.clear();
        }
    }

    static void closed(Peer &peer, std::vector<Event> &events) {
        peer.stream.close();
        events.push_back({.peer = peer.index, .kind = Event::Kind::closed});
    }

    void complete(const OVERLAPPED_ENTRY &entry, std::vector<Event> &events) {
        auto &peer = *peers[entry.lpCompletionKey];
        if (entry.lpOverlapped == &peer.ending.overlapped) {
            peer.gone = true;
            return;
        }
        const bool failed = entry.lpOverlapped->Internal != 0;
        if (entry.lpOverlapped == &peer.writing.overlapped) {
            peer.writing.active = false;
            if (failed)
                peer.outgoing.clear();
            write(peer);
            return;
        }
        peer.reading.active = false;
        if (failed) {
            if (peer.stream.native() != Stream::none)
                closed(peer, events);
            return;
        }
        const auto bytes = std::span(peer.incoming).first(entry.dwNumberOfBytesTransferred);
        events.push_back({.peer = peer.index, .kind = Event::Kind::bytes, .bytes = Bytes(bytes.begin(), bytes.end())});
        read(peer, events);
    }

    // Report the end of a process once everything that it sent is here. Its read is still waiting then, or its
    // channel is closed. A program that it started may hold the channel, so don't wait for that.
    void reportEnded(std::vector<Event> &events) {
        for (const auto &owned : peers) {
            auto &peer = *owned;
            if (!peer.running || !peer.gone || (peer.reading.active && HasOverlappedIoCompleted(&peer.reading.overlapped)))
                continue;
            peer.running = false;
            peer.stream.close();
            DWORD      code  = 0;
            const bool known = ::GetExitCodeProcess(peer.process.get(), &code) != FALSE;
            events.push_back({.peer = peer.index,
                              .kind = Event::Kind::ended,
                              .end  = {.kind = known ? ProcessEnd::Kind::exited : ProcessEnd::Kind::unknown, .code = code}});
        }
    }
};

Hub::Hub() : impl_(std::make_unique<Impl>()) {}
// Only end() leaves the supervisor, so nothing that the system still uses is ever freed.
Hub::~Hub() = default;

auto Hub::adopt(Stream stream) -> std::size_t { return impl_->add(std::move(stream), {}); }

auto Hub::launch(std::string_view mode) -> std::size_t {
    auto started = start(mode, impl_->job);
    return impl_->add(std::move(started.stream), std::move(started.process));
}

void Hub::send(std::size_t peer, Bytes bytes) {
    auto &target = *impl_->peers[peer];
    target.outgoing.add(bytes);
    impl_->write(target);
}

auto Hub::sent(std::size_t peer) const -> bool {
    const auto &target = *impl_->peers[peer];
    return target.outgoing.empty() && !target.writing.active;
}

auto Hub::wait(Clock::time_point deadline) -> std::vector<Event> {
    std::vector<Event> events;
    for (const auto &peer : impl_->peers)
        impl_->read(*peer, events);
    impl_->reportEnded(events);

    // Take what is there without waiting if there is something to report already.
    std::array<OVERLAPPED_ENTRY, 64> entries{};
    ULONG                            count = 0;
    const DWORD                      time  = events.empty() ? waitTime(deadline) : 0;
    if (::GetQueuedCompletionStatusEx(impl_->port.get(), entries.data(), static_cast<ULONG>(entries.size()), &count, time, FALSE))
        for (const auto &entry : std::span(entries).first(count))
            impl_->complete(entry, events);
    impl_->reportEnded(events);
    return events;
}

auto Hub::isEnding(std::size_t) const -> bool { return false; }

void Hub::stopProcesses() { (void)::TerminateJobObject(impl_->job.get(), stopped_code); }

auto Hub::processesGone() -> bool {
    return jobIsEmpty(impl_->job) && std::ranges::none_of(impl_->peers, [](const auto &peer) { return peer->running; });
}

void Hub::end() {
    // The job of the processes closes with this one, which ends whatever is left in it.
    endNow(0);
}

} // namespace gentest::detail::team
