#pragma once

#include "gentest/detail/runtime_export.h"

#include <memory>
#include <string_view>

namespace gentest {

enum class FrameworkPhase { setup, call, teardown };

namespace detail {
struct FrameworkSubject;

class GENTEST_RUNTIME_API FrameworkPhaseScope {
  public:
    explicit FrameworkPhaseScope(FrameworkPhase phase, bool fixture = false, std::string_view name = {}) noexcept;
    ~FrameworkPhaseScope();
    FrameworkPhaseScope(const FrameworkPhaseScope &)                     = delete;
    auto operator=(const FrameworkPhaseScope &) -> FrameworkPhaseScope & = delete;

  private:
    std::shared_ptr<FrameworkSubject> subject_;
    FrameworkPhase                    phase_;
    bool                              fixture_;
    std::string_view                  name_;
};

} // namespace detail
} // namespace gentest
