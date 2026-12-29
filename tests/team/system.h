#pragma once

// What the tests do to processes from outside. Everything else in them is portable.

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
// clang-format off
#include <windows.h>
#include <tlhelp32.h> // Needs windows.h.
// clang-format on
#else
#include <csignal>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/mman.h>
#include <sys/syscall.h>
#endif
#endif

namespace team {

inline auto environment(const char *name) -> std::string {
#if defined(_WIN32)
    char       text[1024] = {};
    const auto size       = ::GetEnvironmentVariableA(name, text, sizeof(text));
    return {text, size};
#else
    const char *text = std::getenv(name);
    return text ? text : "";
#endif
}

inline void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

#if defined(_WIN32)
inline auto processId() -> std::int64_t { return static_cast<std::int64_t>(::GetCurrentProcessId()); }
inline auto parentId() -> std::int64_t {
    const HANDLE   all = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32 entry{};
    entry.dwSize        = sizeof(entry);
    std::int64_t parent = 0;
    for (BOOL more = ::Process32First(all, &entry); more; more = ::Process32Next(all, &entry))
        if (entry.th32ProcessID == ::GetCurrentProcessId())
            parent = entry.th32ParentProcessID;
    ::CloseHandle(all);
    return parent;
}
inline void killProcess(std::int64_t process) {
    const HANDLE handle = ::OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(process));
    ::TerminateProcess(handle, 9);
    ::CloseHandle(handle);
}
inline void freezeProcess(std::int64_t process) {
    using Suspend     = LONG(NTAPI *)(HANDLE);
    const auto handle = ::OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, static_cast<DWORD>(process));
    const auto freeze =
        reinterpret_cast<Suspend>(reinterpret_cast<void *>(::GetProcAddress(::GetModuleHandleA("ntdll"), "NtSuspendProcess")));
    freeze(handle);
    ::CloseHandle(handle);
}
#else
inline auto processId() -> std::int64_t { return ::getpid(); }
inline auto parentId() -> std::int64_t { return ::getppid(); }
inline void killProcess(std::int64_t process) { ::kill(static_cast<pid_t>(process), SIGKILL); }
inline void freezeProcess(std::int64_t process) { ::kill(static_cast<pid_t>(process), SIGSTOP); }
#endif

// A function of a library whose path is in an environment variable. The library stays loaded.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): each caller names both.
template <class F> auto fromLibrary(const char *variable, const char *name) -> F * {
    const auto path = environment(variable);
#if defined(_WIN32)
    const auto found = reinterpret_cast<void *>(::GetProcAddress(::LoadLibraryA(path.c_str()), name));
#else
    void *library = ::dlopen(path.c_str(), RTLD_NOW);
    void *found   = library ? ::dlsym(library, name) : nullptr;
    if (!found)
        (void)std::fprintf(stderr, "%s\n", ::dlerror());
#endif
    if (!found)
        std::abort();
    return reinterpret_cast<F *>(found);
}

// A line that the script finds, even if this process is killed next.
inline void say(const char *name, std::int64_t value) {
    std::printf("%s=%lld\n", name, static_cast<long long>(value));
    (void)std::fflush(stdout);
}

} // namespace team
