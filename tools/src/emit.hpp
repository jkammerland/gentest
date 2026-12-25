// Emission for generated registration/mock artifacts.
#pragma once

#include "model.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace gentest::codegen {

// Replace the file in one step, and leave its timestamp alone when the content is the same.
bool write_file_atomic_if_changed(const std::filesystem::path &path, std::string_view content);

// Select a Ninja Multi-Config database without changing the timestamp of identical output.
bool write_filtered_compdb(const std::filesystem::path &input_dir, const std::filesystem::path &output_dir, std::string_view config);

// Validate the complete generated-artifact output plan before any files are
// written. Returns false and sets `error` for invalid slots or path collisions.
bool validate_generated_artifact_outputs(const CollectorOptions &options, std::string &error);

// Each worker records the exact bytes it rendered for its own slot.
struct RegistrationSlot {
    std::string source_hash;
    std::string header_hash;
};
using RegistrationInventory = std::vector<RegistrationSlot>;

// Publish only after all generated files and the depfile have succeeded.
bool write_artifact_manifest(const CollectorOptions &options, const RegistrationInventory &inventory);

// Write generated registration/mock artifacts. Returns 0 on success.
int emit(const CollectorOptions &options, const std::vector<TestCaseInfo> &cases, const std::vector<FixtureDeclInfo> &fixtures,
         const std::vector<MockClassInfo> &mocks, RegistrationInventory *inventory = nullptr);

} // namespace gentest::codegen
