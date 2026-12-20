#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gentest::codegen {

struct AttributeSummary;

enum class AxisNumberKind { Integer, Floating, Unsupported };

struct AxisType {
    AxisNumberKind kind;
    std::string    spelling;
};

struct ScalarAxis {
    std::string              name;
    std::vector<std::string> values;
    bool                     numeric = false;
};

// Names have already been checked against the declared function parameters.
std::optional<std::vector<ScalarAxis>> expand_scalar_axes(const AttributeSummary &summary, const std::map<std::string, AxisType> &types,
                                                          const std::function<void(const std::string &)> &report);

} // namespace gentest::codegen
