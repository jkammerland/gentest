#pragma once

#include <filesystem>
#include <llvm/ADT/SmallString.h>
#include <llvm/Config/llvm-config.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/FileUtilities.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Support/xxhash.h>
#include <string>

namespace gentest::codegen::snapshot {
inline std::string binary_id(const std::string &path) {
    auto binary = llvm::MemoryBuffer::getFile(path, false, false);
    if (!binary)
        return {};
#if LLVM_VERSION_MAJOR >= 23
    return std::to_string(llvm::xxh3_64bits(reinterpret_cast<const uint8_t *>((*binary)->getBufferStart()), (*binary)->getBufferSize()));
#else
    return std::to_string(llvm::xxh3_64bits((*binary)->getBuffer()));
#endif
}

template <class Hash> void append(Hash &key, llvm::StringRef s) {
    key.update(std::to_string(s.size()));
    key.update(":");
    key.update(s);
}

template <class Hash> std::string digest(Hash key, llvm::StringRef payload) {
    key.update(payload);
    auto hash = key.final();
    return {reinterpret_cast<const char *>(hash.data()), hash.size()};
}

template <class Hash> std::string write_snapshot(const std::filesystem::path &path, const Hash &key, llvm::StringRef bytes) {
    // Reuse is optional. Failed writes must never spoil a successful build.
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec)
        return {};
    llvm::SmallString<256> temp;
    int                    fd = -1;
    if (llvm::sys::fs::createUniqueFile(path.string() + ".%%%%%%", fd, temp))
        return {};
    llvm::FileRemover    cleanup(temp);
    llvm::raw_fd_ostream os(fd, true);
    auto                 id = digest(key, bytes);
    os << id << bytes;
    os.close();
    if (!os.has_error() && !llvm::sys::fs::rename(temp, path.string())) {
        cleanup.releaseFile();
        return id;
    }
    os.clear_error();
    return {};
}

} // namespace gentest::codegen::snapshot
