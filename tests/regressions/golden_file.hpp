#pragma once

#include "gentest/golden_file.h"
#include "gentest/temporary_directory.h"
#include "gentest/test.h"

#include <fstream>

namespace golden_file {

[[gentest::test]] inline void compareOutput(gentest::TemporaryDirectory &directory) {
    directory.keepOnFailure();
    const auto    actual = directory.path() / "output.txt";
    std::ofstream output(actual, std::ios::binary);
    output << "header\nreceived\n";
    output.close();
    gentest::require(output.good(), "write the generated output");

    gentest::expect_golden_file(actual, "baseline.txt");
    gentest::record_property("comparison_completed", true);
}

[[gentest::test]] inline void compareFiles() { gentest::expect_golden_file("actual.txt", "baseline.txt"); }

} // namespace golden_file
