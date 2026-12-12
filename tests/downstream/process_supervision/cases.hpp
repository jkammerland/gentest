#pragma once

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <gentest/test.h>
#include <stdexcept>
#include <string>
#include <thread>

namespace service {

namespace fs = std::filesystem;
using namespace gentest::asserts;
using namespace std::chrono_literals;

inline auto work() -> fs::path {
    const auto *dir = std::getenv("SERVICE_TEST_DIR");
    if (!dir)
        throw std::runtime_error("Run the service tests through the controller");
    return dir;
}

inline void publish(const fs::path &path, const std::string &value = {}) {
    auto pending = path;
    pending += ".pending";
    std::ofstream output;
    output.exceptions(std::ios::badbit | std::ios::failbit);
    output.open(pending);
    output << value;
    output.close();
    fs::rename(pending, path);
}

inline void waitFor(const fs::path &path) {
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (!fs::exists(path)) {
        if (fs::exists(path.parent_path() / "failed"))
            throw std::runtime_error("Worker supervision failed");
        if (std::chrono::steady_clock::now() >= deadline)
            throw std::runtime_error("Timed out waiting for " + path.string());
        std::this_thread::sleep_for(10ms);
    }
}

[[using gentest: test("start")]]
inline void start() {
    const auto dir = work();
    publish(dir / "start");
    waitFor(dir / "ready");

    // Exercise partial setup with a live worker and no published service.
    ASSERT_FALSE(fs::exists(dir / "fail-setup"), "injected setup failure");
    publish(dir / "published");
}

inline void request(const std::string &word, const std::string &expected) {
    const auto dir = work();
    publish(dir / ("entered-" + word));
    ASSERT_TRUE(fs::exists(dir / "published"));
    ASSERT_TRUE(fs::exists(dir / "ready"));

    publish(dir / "request", word);
    waitFor(dir / "response");
    std::string response;
    std::getline(std::ifstream(dir / "response"), response);
    fs::remove(dir / "response");
    EXPECT_EQ(response, expected);
}

[[using gentest: test("client/first")]]
inline void first() {
    request("first", "FIRST");
}

[[using gentest: test("client/second")]]
inline void second() {
    request("second", "SECOND");
}

[[using gentest: test("stop")]]
inline void stop() {
    const auto dir = work();
    if (!fs::exists(dir / "start"))
        return;

    if (!fs::exists(dir / "stop"))
        publish(dir / "stop");
    waitFor(dir / "retired");
}

} // namespace service
