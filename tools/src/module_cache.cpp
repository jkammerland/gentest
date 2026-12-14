#include "module_cache.hpp"

#include "cache_snapshot.hpp"

#include <array>
#include <llvm/Support/Program.h>
#include <optional>

namespace gentest::codegen {
namespace fs = std::filesystem;
using snapshot::append;
using snapshot::digest;

namespace {
// Record both contents and timestamps. Clang checks timestamps when loading
// a PCM even when an editor writes back identical bytes.
std::string input_fingerprint(const std::vector<std::string> &inputs) {
    llvm::BLAKE3 key;
    for (const auto &path : inputs) {
        std::error_code ec;
        const auto      time = fs::last_write_time(path, ec);
        auto            file = llvm::MemoryBuffer::getFile(path, false, false);
        if (ec || !file)
            return {};
        append(key, path);
        append(key, std::to_string(time.time_since_epoch().count()));
        append(key, (*file)->getBuffer());
    }
    return digest(key, {});
}
} // namespace

bool ModuleCache::restore(const std::vector<std::string> &command, std::string_view directory, const fs::path &pcm,
                          std::string_view generator) {
    if (command.size() < 5 || command[command.size() - 4] != "--precompile" || command.back() != pcm.string() ||
        !fs::path{directory}.is_absolute() || !fs::path{command.front()}.is_absolute())
        return false;

    // Extra driver inputs (plugins, PCHs, module maps, response files, ...)
    // may affect the AST independently of the textual dependency graph.
    for (const auto &arg : command) {
        if (arg.starts_with('@') || arg.starts_with("-fmodule") || arg.starts_with("-fprebuilt") || arg.starts_with("-fplugin") ||
            arg.starts_with("-include-pch") || arg.starts_with("-ivfsoverlay") || arg.starts_with("--config") || arg == "-Xclang" ||
            arg.starts_with("-working-directory") || arg == "-P")
            return false;
    }
    const auto compiler = snapshot::binary_id(command.front());
    if (compiler.empty())
        return false;

    append(key_, generator);
    append(key_, compiler);
    append(key_, directory);
    for (const auto &arg : command)
        if (arg != pcm.string())
            append(key_, arg);

    // Probe with the same driver. A new shadowing header or __has_include
    // branch can change the result without touching any previous input.
    const std::string                                   deps      = pcm.string() + ".d";
    const std::string                                   output    = pcm.string() + ".ii";
    const std::string                                   errors    = pcm.string() + ".err";
    const std::string                                   cwd       = "-working-directory=" + std::string{directory};
    const std::array<std::optional<llvm::StringRef>, 3> redirects = {std::nullopt, std::nullopt, errors};
    std::error_code                                     ec;

    // Include the effective frontend flags (target CPU, environment and
    // implicit driver defaults). Ignore only the private output filename.
    std::vector<llvm::StringRef> driver(command.begin(), command.end() - 1);
    driver.insert(driver.end(), {"gentest.pcm", cwd, "-###"});
    const std::string                                   trace_path       = pcm.string() + ".driver";
    const std::array<std::optional<llvm::StringRef>, 3> driver_redirects = {std::nullopt, std::nullopt, trace_path};
    if (llvm::sys::ExecuteAndWait(command.front(), driver, std::nullopt, driver_redirects) != 0)
        return false;
    auto trace = llvm::MemoryBuffer::getFile(trace_path, false, false);
    if (!trace)
        return false;
    const auto flags = (*trace)->getBuffer();
    if (!flags.contains("-emit-module-interface") || flags.contains("Configuration file:") || flags.contains("-include-pch") ||
        flags.contains("-fmodule-file=") || flags.contains("-ivfsoverlay") || flags.contains("-load"))
        return false;
    append(key_, flags);

    std::vector<llvm::StringRef> args(command.begin(), command.end() - 4);
    args.insert(args.end(), {cwd, "-E", "-dD", "-CC", "-Werror=date-time", "-MD", "-MF", deps, "-MT", "pcm", command[command.size() - 3],
                             "-o", output});
    if (llvm::sys::ExecuteAndWait(command.front(), args, std::nullopt, redirects) != 0 || fs::file_size(errors, ec) != 0 || ec)
        return false;

    auto pp      = llvm::MemoryBuffer::getFile(output, false, false);
    auto depfile = llvm::MemoryBuffer::getFile(deps, false, false);
    if (!pp || !depfile || (*pp)->getBuffer().empty())
        return false;
    append(key_, (*pp)->getBuffer());

    // Accept only plain absolute paths in Clang's Make depfile. Escaped
    // names or ambiguous input lists fall back to ordinary compilation.
    auto names = (*depfile)->getBuffer();
    if (!names.consume_front("pcm:"))
        return false;
    while (!(names = names.ltrim()).empty()) {
        if (names.consume_front("\\\n"))
            continue;
        auto name = names.take_front(names.find_first_of(" \t\r\n"));
        if (name.front() != '/' || name.find_first_of("\\$#") != llvm::StringRef::npos)
            return false;
        inputs_.push_back(name.str());
        names = names.drop_front(name.size());
    }
    if (inputs_.empty())
        return false;
    fingerprint_ = input_fingerprint(inputs_);
    if (fingerprint_.empty())
        return false;
    append(key_, fingerprint_);

    path_        = pcm.parent_path().parent_path() / ".gentest-module";
    diagnostics_ = pcm.string() + ".diagnostics";
    auto file    = llvm::MemoryBuffer::getFile(path_.string(), false, false);
    if (!file || (*file)->getBufferSize() <= 32)
        return false;
    const auto bytes   = (*file)->getBuffer();
    const auto payload = bytes.drop_front(32);
    if (bytes.take_front(32) != digest(key_, payload))
        return false;

    llvm::raw_fd_ostream out(pcm.string(), ec);
    if (ec)
        return false;
    out << payload;
    out.close();
    const bool success = !out.has_error();
    out.clear_error();
    return success;
}

int ModuleCache::run(const std::string &program, llvm::ArrayRef<llvm::StringRef> args, std::string &error) {
    if (path_.empty())
        return llvm::sys::ExecuteAndWait(program, args, std::nullopt, {}, 0, 0, &error);

    // A hit must never silence diagnostics from semantic analysis.
    const std::array<std::optional<llvm::StringRef>, 3> redirects = {std::nullopt, std::nullopt, diagnostics_};
    const int rc       = llvm::sys::ExecuteAndWait(program, args, std::nullopt, redirects, 0, 0, &error);
    auto      messages = llvm::MemoryBuffer::getFile(diagnostics_, false, false);
    if (!messages || !(*messages)->getBuffer().empty()) {
        path_.clear();
        if (messages)
            llvm::errs() << (*messages)->getBuffer();
    }
    return rc;
}

void ModuleCache::store(const fs::path &pcm) const {
    if (path_.empty() || input_fingerprint(inputs_) != fingerprint_)
        return;
    if (auto file = llvm::MemoryBuffer::getFile(pcm.string(), false, false))
        snapshot::write_snapshot(path_, key_, (*file)->getBuffer());
}

} // namespace gentest::codegen
