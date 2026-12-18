#pragma once

#include "basket.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <vector>

// Report each executed input even when a framework lists several rows as one test.
inline void record(const char *group, const char *name, int value = 0) { std::fprintf(stderr, "mixed/%s/%s/%d\n", group, name, value); }

template <class T> void record_type(const char *group) {
    static_assert(std::is_same_v<T, int> || std::is_same_v<T, long>);
    record(group, std::is_same_v<T, int> ? "int" : "long");
}
