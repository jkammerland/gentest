// A library that a test loads. It uses the runtime inside the test program, which Windows doesn't allow.

#include "gentest/team.h"

void late() {}

extern "C" __attribute__((visibility("default"))) void addLate(gentest::Team &team) { team.add<late>(); }
