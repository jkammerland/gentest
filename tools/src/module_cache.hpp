#pragma once

#include <filesystem>
#include <llvm/ADT/ArrayRef.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/Support/BLAKE3.h>
#include <string>
#include <string_view>
#include <vector>

namespace gentest::codegen {

// One replaceable snapshot per output directory. Importers only ever see
// their invocation's private copy, including during concurrent builds.
class ModuleCache {
  public:
    bool               restore(const std::vector<std::string> &command, std::string_view directory, const std::filesystem::path &pcm,
                               std::string_view generator);
    int                run(const std::string &program, llvm::ArrayRef<llvm::StringRef> args, std::string &error);
    void               store(const std::filesystem::path &pcm);
    const std::string &identity() const { return identity_; }

  private:
    std::filesystem::path    path_;
    std::string              identity_;
    std::string              diagnostics_;
    llvm::BLAKE3             key_;
    std::vector<std::string> inputs_;
    std::string              fingerprint_;
};
} // namespace gentest::codegen
