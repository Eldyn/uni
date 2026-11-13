#include <doctest/doctest.h>

#include <content/content_validate.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

/**
 * @file content_fixtures_test.cpp
 * @brief Shared bundle fixtures: the C++ gate must agree with the zod
 *        schemas on every file in tests/fixtures/content.
 */

namespace fs = std::filesystem;
using nlohmann::json;
using uni::content::ValidateBundle;

namespace {

fs::path FixtureRoot() {
    fs::path path(__FILE__);
    while (!path.empty()) {
        std::error_code error;
        const fs::path candidate = path / "tests" / "fixtures" / "content";
        if (fs::is_directory(candidate, error)) return candidate;
        const fs::path parent = path.parent_path();
        if (parent == path) break;
        path = parent;
    }
    return {};
}

std::vector<fs::path> JsonFiles(const fs::path& directory) {
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (entry.path().extension() == ".json") files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    return files;
}

json ReadJson(const fs::path& file) {
    std::ifstream stream(file);
    return json::parse(stream);
}

bool AnyAsset(const std::string&) { return true; }

}  // namespace

TEST_CASE("content fixtures: every valid bundle is accepted") {
    const auto files = JsonFiles(FixtureRoot() / "valid");
    REQUIRE(!files.empty());
    for (const auto& file : files) {
        CAPTURE(file.filename().string());
        const json bundle = ReadJson(file);
        try {
            ValidateBundle(bundle, AnyAsset);
        } catch (const std::exception& error) {
            FAIL_CHECK(error.what());
        }
    }
}

TEST_CASE("content fixtures: every invalid bundle is rejected") {
    const auto files = JsonFiles(FixtureRoot() / "invalid");
    REQUIRE(!files.empty());
    for (const auto& file : files) {
        CAPTURE(file.filename().string());
        const json bundle = ReadJson(file);
        CHECK_THROWS_AS(ValidateBundle(bundle, AnyAsset), std::runtime_error);
    }
}
