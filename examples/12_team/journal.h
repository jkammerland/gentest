#pragma once

// The code under test: a file that several programs append to.

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace journal {

inline void append(const std::filesystem::path &file, const std::string &entry) {
    std::ofstream(file, std::ios::app) << entry + "\n" << std::flush;
}

inline auto entries(const std::filesystem::path &file) -> std::vector<std::string> {
    std::vector<std::string> all;
    std::ifstream            input(file);
    for (std::string entry; std::getline(input, entry);)
        all.push_back(entry);
    return all;
}

} // namespace journal
