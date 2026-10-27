#include <doctest/doctest.h>

#include <nlohmann/json.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include <uni_mods/schema_export.hpp>

namespace {

namespace fs = std::filesystem;

fs::path ProjectRoot() {
    fs::path path(__FILE__);
    while (!path.empty()) {
        std::error_code error;
        if (fs::is_directory(path / "contract" / "schemas", error)) {
            return path;
        }
        const fs::path parent = path.parent_path();
        if (parent == path) {
            break;
        }
        path = parent;
    }
    return {};
}

std::string ReadText(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(stream)),
                       std::istreambuf_iterator<char>());
}

class ScratchDirectory {
public:
    explicit ScratchDirectory(const std::string& name) {
        static std::size_t counter = 0;
        path_ = fs::temp_directory_path() /
                ("uni_mods_schema_" + name + "_" + std::to_string(++counter));
        std::error_code error;
        fs::remove_all(path_, error);
        fs::create_directories(path_);
    }

    ~ScratchDirectory() {
        std::error_code error;
        fs::remove_all(path_, error);
    }

    ScratchDirectory(const ScratchDirectory&) = delete;
    ScratchDirectory& operator=(const ScratchDirectory&) = delete;

    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

struct RunResult {
    int code = 0;
    std::string out;
    std::string err;
};

RunResult Run(const std::vector<std::string>& args) {
    std::ostringstream out;
    std::ostringstream err;
    const int code = uni_mods::RunSchemaCommand(args, out, err);
    return RunResult{code, out.str(), err.str()};
}

}  // namespace

TEST_SUITE("uni_mods schema") {

TEST_CASE("schema_out_matches_the_checked_in_contract") {
    ScratchDirectory scratch("drift");
    const RunResult result =
        Run({"schema", "--out", scratch.path().generic_string()});

    CHECK(result.code == 0);
    CHECK(result.err.empty());
    CHECK(result.out == "wrote 13 schema(s) to "
                        + scratch.path().generic_string() + "\n");

    const fs::path contract = ProjectRoot() / "contract" / "schemas";
    std::map<std::string, std::string> expected;
    for (const fs::directory_entry& entry : fs::directory_iterator(contract)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".json") {
            continue;
        }
        expected[entry.path().filename().generic_string()] =
            ReadText(entry.path());
    }
    REQUIRE(expected.size() == 13);

    for (const auto& [name, content] : expected) {
        CAPTURE(name);
        const fs::path emitted = scratch.path() / name;
        REQUIRE(fs::is_regular_file(emitted));
        CHECK(ReadText(emitted) == content);
    }

    std::size_t emitted_count = 0;
    for (const fs::directory_entry& entry :
         fs::directory_iterator(scratch.path())) {
        if (entry.is_regular_file()) ++emitted_count;
    }
    CHECK(emitted_count == expected.size());
}

TEST_CASE("every_emitted_schema_is_valid_json") {
    for (const uni_mods::SchemaDocument& document :
         uni_mods::SchemaDocuments()) {
        CAPTURE(document.name);
        const nlohmann::json parsed =
            nlohmann::json::parse(document.content.begin(), document.content.end());
        CHECK(parsed.is_object());
        CHECK(parsed.contains("$schema"));
        const bool typed = parsed.contains("type") || parsed.contains("oneOf");
        CHECK(typed);
    }
}

TEST_CASE("mod_schema_is_the_v1_shape") {
    const uni_mods::SchemaDocument* mod = nullptr;
    for (const uni_mods::SchemaDocument& document :
         uni_mods::SchemaDocuments()) {
        if (document.name == "mod") mod = &document;
    }
    REQUIRE(mod != nullptr);
    const nlohmann::json schema =
        nlohmann::json::parse(mod->content.begin(), mod->content.end());

    CHECK(schema["required"] == nlohmann::json::array({"identifier", "name", "version"}));
    CHECK(schema["properties"]["id"] == false);
    CHECK(schema["properties"]["api"] == false);
    CHECK(schema["properties"]["dev_only"] == false);
    const nlohmann::json& settings = schema["properties"]["settings"]["items"];
    CHECK(settings["required"] ==
          nlohmann::json::array({"id", "type", "default"}));
    CHECK(settings["properties"]["type"]["enum"] ==
          nlohmann::json::array({"int"}));
    CHECK(settings["properties"]["default"]["type"] == "integer");
}

TEST_CASE("schema_out_rewrites_cleanly") {
    ScratchDirectory scratch("twice");
    const RunResult first =
        Run({"schema", "--out", scratch.path().generic_string()});
    REQUIRE(first.code == 0);
    const std::string before =
        ReadText(scratch.path() / "rules.schema.json");
    const RunResult second =
        Run({"schema", "--out", scratch.path().generic_string()});
    CHECK(second.code == 0);
    CHECK(ReadText(scratch.path() / "rules.schema.json") == before);
}

TEST_CASE("schema_usage_errors") {
    const char* kUsage = "usage: uni-mods schema --out <dir>\n";

    const RunResult missing = Run({"schema"});
    CHECK(missing.code == 2);
    CHECK(missing.err == kUsage);

    const RunResult no_value = Run({"schema", "--out"});
    CHECK(no_value.code == 2);
    CHECK(no_value.err == std::string("--out needs a value\n") + kUsage);

    const RunResult twice = Run({"schema", "--out", "a", "--out", "b"});
    CHECK(twice.code == 2);
    CHECK(twice.err == std::string("flag \"--out\" given twice\n") + kUsage);

    const RunResult unknown = Run({"schema", "--check", "a"});
    CHECK(unknown.code == 2);
    CHECK(unknown.err == std::string("unknown flag \"--check\"\n") + kUsage);
}

}  // namespace
