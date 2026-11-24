#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

#include <nlohmann/json.hpp>

#include <workshop/bundle.hpp>

#include "uni_mods/pack.hpp"

/**
 * @file uni_mods_pack_test.cpp
 * @brief `uni_mods pack` must emit exactly what the upload route accepts.
 */

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

fs::path ScratchFolder(const std::string& name) {
    const fs::path root = fs::temp_directory_path() /
                          ("uni_pack_" + std::to_string(getpid()) + "_" + name);
    fs::remove_all(root);
    fs::create_directories(root);
    return root;
}

void Write(const fs::path& path, const std::string& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << bytes;
}

std::string Read(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in),
                       std::istreambuf_iterator<char>());
}

json Manifest(const std::string& local_id) {
    return json{{"format_version", "1.0.0"},
                {"mod", {{"identifier", local_id}, {"version", "1.0.0"}}}};
}

}  // namespace

TEST_CASE("uni_mods pack: builds a bundle the server accepts") {
    const fs::path folder = ScratchFolder("valid");
    Write(folder / "mod.json", Manifest("test").dump());
    Write(folder / "kinds" / "x.json", "{}");
    const fs::path target = folder / "out.json";

    std::ostringstream out;
    std::ostringstream err;
    const int code = uni_mods::RunPackCommand(
        {"pack", folder.string(), target.string(), "--namespace", "pack"}, out, err);
    REQUIRE(code == 0);
    CHECK(err.str().empty());
    CHECK(out.str().starts_with("ok "));

    const auto parsed = workshop::ParseBundle(Read(target));
    REQUIRE(parsed.has_value());
    CHECK(parsed->mod_id == "pack:test");  // namespace:local from the manifest

    CHECK(parsed->version == "1.0.0");
    CHECK(parsed->files.size() == 2);
    fs::remove_all(folder);
}

TEST_CASE("uni_mods pack: refuses a folder without mod.json") {
    const fs::path folder = ScratchFolder("no-manifest");
    Write(folder / "kinds" / "x.json", "{}");
    std::ostringstream out;
    std::ostringstream err;
    const int code = uni_mods::RunPackCommand(
        {"pack", folder.string(), (folder / "out.json").string(), "--namespace",
         "pack"},
        out, err);
    CHECK(code == 1);
    CHECK(err.str().find("mod.json") != std::string::npos);
    fs::remove_all(folder);
}

TEST_CASE("uni_mods pack: refuses a file over the per-file cap") {
    const fs::path folder = ScratchFolder("big");
    Write(folder / "mod.json", Manifest("pack:big").dump());
    Write(folder / "huge.bin",
          std::string(workshop::kMaxBundleFileBytes + 1, 'x'));
    std::ostringstream out;
    std::ostringstream err;
    const int code = uni_mods::RunPackCommand(
        {"pack", folder.string(), (folder / "out.json").string(), "--namespace",
         "pack"},
        out, err);
    CHECK(code == 1);
    CHECK(err.str().find("too large") != std::string::npos);
    fs::remove_all(folder);
}

TEST_CASE("uni_mods pack: refuses a manifest without an identifier") {
    const fs::path folder = ScratchFolder("bad-id");
    Write(folder / "mod.json", json{{"format_version", "1.0.0"},
                                    {"mod", {{"version", "1.0.0"}}}}
                                   .dump());
    std::ostringstream out;
    std::ostringstream err;
    const int code = uni_mods::RunPackCommand(
        {"pack", folder.string(), (folder / "out.json").string(), "--namespace",
         "pack"},
        out, err);
    CHECK(code == 1);
    CHECK(err.str().find("valid bundle") != std::string::npos);
    fs::remove_all(folder);
}

TEST_CASE("uni_mods pack: requires a namespace") {
    const fs::path folder = ScratchFolder("no-namespace");
    Write(folder / "mod.json", Manifest("test").dump());
    std::ostringstream out;
    std::ostringstream err;
    const int code = uni_mods::RunPackCommand(
        {"pack", folder.string(), (folder / "out.json").string()}, out, err);
    CHECK(code == 2);
    CHECK(err.str().find("--namespace") != std::string::npos);
    fs::remove_all(folder);
}
