#pragma once

// A minimal owner for launching this executable as its own watched child.
// Only the producer end of the channel is passed to the new process.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#if defined(_WIN32) && !defined(_WIN32_WINNT)
#define _WIN32_WINNT 0x0A00
#endif

#include <gentest/notification_native.h>
#include <span>
#include <stdexcept>
#include <system_error>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

namespace example {
#ifdef _WIN32
inline void check(bool result, const char *what) {
    if (!result)
        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), what);
}

inline auto inheritedEndpoint(const char *number) {
    return gentest::NativeNotificationEndpoint(reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(std::stoull(number))));
}

class Child {
  public:
    Child(std::span<char *>, std::string_view mode, HANDLE endpoint) {
        std::wstring path(32768, L'\0');
        const auto   length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        check(length > 0 && length < path.size(), "locate executable");
        path.resize(length);
        std::wstring command =
            L"child " + std::wstring(mode.begin(), mode.end()) + L" " + std::to_wstring(reinterpret_cast<std::uintptr_t>(endpoint));

        SIZE_T size{};
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<std::max_align_t> storage((size + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
        STARTUPINFOEXW                startup{};
        startup.StartupInfo.cb  = sizeof(startup);
        startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        check(InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size), "initialize attribute list");
        PROCESS_INFORMATION info{};
        const BOOL started = SetHandleInformation(endpoint, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT) &&
                             UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &endpoint,
                                                       sizeof(endpoint), nullptr, nullptr) &&
                             CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT, nullptr,
                                            nullptr, &startup.StartupInfo, &info);
        const auto error   = GetLastError();
        SetHandleInformation(endpoint, HANDLE_FLAG_INHERIT, 0);
        DeleteProcThreadAttributeList(startup.lpAttributeList);
        if (!started)
            throw std::system_error(static_cast<int>(error), std::system_category(), "launch child");
        CloseHandle(info.hThread);
        process_ = info.hProcess;
    }
    Child(const Child &)            = delete;
    Child &operator=(const Child &) = delete;
    ~Child() {
        if (WaitForSingleObject(process_, 0) == WAIT_TIMEOUT)
            TerminateProcess(process_, 1);
        CloseHandle(process_);
    }
    HANDLE get() const { return process_; }
    bool   succeeded() const {
        DWORD code{};
        return WaitForSingleObject(process_, 0) == WAIT_OBJECT_0 && GetExitCodeProcess(process_, &code) && code == 0;
    }

  private:
    HANDLE process_{};
};
#else
inline void check(int error, const char *what) {
    if (error != 0)
        throw std::system_error(error, std::generic_category(), what);
}

inline auto inheritedEndpoint(const char *number) { return gentest::NativeNotificationEndpoint(std::stoi(number)); }

class Child {
  public:
    Child(std::span<char *> command, std::string_view mode, int endpoint) {
        const int           target = endpoint == 3 ? 4 : 3;
        std::string         action(mode), number = std::to_string(target);
        std::vector<char *> args(command.begin(), command.end());
        args.insert(args.end(), {action.data(), number.data(), nullptr});
        posix_spawn_file_actions_t actions{};
        check(::posix_spawn_file_actions_init(&actions), "prepare launch");
        auto error = ::posix_spawn_file_actions_adddup2(&actions, endpoint, target);
        if (!error)
            error = ::posix_spawnp(&pid_, args.front(), &actions, nullptr, args.data(), environ);
        ::posix_spawn_file_actions_destroy(&actions);
        check(error, "launch child");
    }
    Child(const Child &)            = delete;
    Child &operator=(const Child &) = delete;
    ~Child() {
        if (pid_ > 0) {
            ::kill(pid_, SIGKILL);
            while (::waitpid(pid_, nullptr, 0) < 0 && errno == EINTR) {}
        }
    }

    int  get() const { return pid_; }
    bool succeeded() {
        int   status{};
        pid_t result{};
        do {
            result = ::waitpid(pid_, &status, WNOHANG);
        } while (result == -1 && errno == EINTR);
        if (result != pid_)
            return false;
        pid_ = -1;
        return WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }

  private:
    pid_t pid_{-1};
};
#endif
} // namespace example
