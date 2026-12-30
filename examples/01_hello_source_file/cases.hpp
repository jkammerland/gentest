#pragma once

#include "gentest/attributes.h"

namespace hello_source_file {

[[gentest::test]]
void addition();

[[gentest::test]]
void greeting();

} // namespace hello_source_file
