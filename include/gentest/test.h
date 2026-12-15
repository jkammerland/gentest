#pragma once

// Synchronous tests with assertions, logging, recording, and skip/xfail support.
// For test bodies that only need assertions, include gentest/assertions.h.
// Use gentest/runner.h for async tests, fixtures, or manual registration.

#include "gentest/assertions.h"
#include "gentest/attributes.h"
#include "gentest/context.h"
#include "gentest/diagnostics.h"
#include "gentest/record.h"
