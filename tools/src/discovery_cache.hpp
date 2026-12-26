#pragma once

#include "model.hpp"
#include "tooling_support.hpp"

#include <llvm/Support/SHA256.h>
#include <string>
#include <string_view>

namespace clang {
class CompilerInstance;
namespace tooling {
class ClangTool;
}
} // namespace clang

namespace gentest::codegen {

// Only cache the inputs to the target-wide merge. Ownership, conflicts and
// fixture resolution depend on the other slots and must always be recomputed.
struct Discovery {
    std::vector<TestCaseInfo>    cases;
    std::vector<FixtureDeclInfo> fixtures;
    std::vector<std::string>     dependencies;
};

struct DiscoveryContext {
    std::string_view fingerprint;
    std::string_view module_arg{};
};

class DiscoveryCache {
  public:
    DiscoveryCache(const CollectorOptions &options, const ListedInputs &listed_inputs, std::string_view generator, std::size_t slot,
                   DiscoveryContext context);

    // Check an existing entry with the preprocessor before running Sema.
    bool load(clang::tooling::ClangTool &tool, Discovery &out) const;
    void observe(clang::CompilerInstance &compiler);
    void store(Discovery &result) const;

    static std::string generator_id(const char *program);

  private:
    std::filesystem::path path_;
    std::filesystem::path registration_;
    const ListedInputs   *listed_inputs_;
    std::string           module_arg_;
    bool                  fallback_;
    llvm::SHA256          key_;
    bool                  usable_ = false;
};

// A listed header may borrow a C++ source command from the generated target.
void prepare_header_input(clang::CompilerInstance &compiler);

} // namespace gentest::codegen
