#include <doctest/doctest.h>

#include <match/modload/vocabulary.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

/**
 * @file old_event_names_guard_test.cpp
 * @brief No source file names an old event or an old envelope field.
 *
 * The event contract renamed nine events and two envelope fields. The old
 * names are gone from the engine, the contract, the mods, the tests and the
 * client. This test scans the files and fails when one old name returns.
 *
 * The old names are built from parts so that this file stays clean. A mod hook
 * keeps its bare name (`match_end`, `window_open`, `window_close`): a hook is
 * not an event. Only two files are hook tables and may name one inside quotes:
 * `src/match/modload/event_catalogue.cpp` and the test that pins it,
 * `tests/unit/event_catalogue_test.cpp`. Every other scanned file stays as
 * strict as before, so emitting a hook name as a wire event is still reported.
 */

namespace fs = std::filesystem;

namespace {

fs::path ProjectRoot() {
    fs::path path(__FILE__);
    while (!path.empty()) {
        std::error_code error;
        if (fs::is_directory(path / "contract" / "schemas", error)) {
            return path;
        }
        const fs::path parent = path.parent_path();
        if (parent == path) break;
        path = parent;
    }
    return {};
}

std::vector<std::string> OldEventNames() {
    return {std::string("window") + "_open",
            std::string("window") + "_response",
            std::string("window") + "_close",
            std::string("prompt") + "_open",
            std::string("prompt") + "_close",
            std::string("roll") + "_result",
            std::string("outcome") + "_result",
            std::string("place") + "ment",
            std::string("match") + "_end"};
}

std::string Alternation(const std::vector<std::string>& names) {
    std::string out;
    for (const std::string& name : names) {
        out += (out.empty() ? "" : "|") + name;
    }
    return out;
}

bool IsScannedFile(const fs::path& path) {
    static const std::set<std::string> kExtensions = {
        ".cpp", ".hpp", ".h", ".ts", ".svelte", ".json", ".yaml", ".md"};
    return kExtensions.count(path.extension().string()) > 0;
}

bool IsExcluded(const fs::path& relative) {
    static const std::set<std::string> kSkippedDirectories = {
        "node_modules", "build", "docs", ".git", ".svelte-kit", "src-tauri"};
    for (const fs::path& part : relative) {
        if (kSkippedDirectories.count(part.string()) > 0) return true;
    }
    const std::string name = relative.filename().string();
    return name == "CHANGELOG.md" || name == "old_event_names_guard_test.cpp"
           || name == "oldEventNames.guard.test.ts";
}

bool IsHookLine(const fs::path& relative, const std::string& line) {
    const std::string name = relative.filename().string();
    if (name == "vocabulary.hpp" || name == "hooks.hpp"
        || name == "analytics.svelte.ts") {
        return true;
    }
    if (line.find("nalytics") != std::string::npos) return true;
    if (line.find("callsFor(") != std::string::npos) return true;
    if (line.find("hook") != std::string::npos) return true;
    if (line.find("Hook") != std::string::npos) return true;
    // INFO: the match history table has a `placement` column. It is not an
    //       event.
    if (line.find("Get<int>(\"placement\")") != std::string::npos) return true;
    static const std::regex kHookCall(R"((Before|After)\()");
    return std::regex_search(line, kHookCall);
}

/**
 * @brief True when every quoted old name on the line is a catalog hook name.
 *
 * A hook keeps its bare name and is not an event, so a table row such as
 * `{"window_open", ...}` or a comment naming one must not be reported. A line
 * that also names a real old event is not a hook line. Callers apply this only
 * to `IsHookTable()` files: an `Emit("window_open", ...)` or a JSON
 * `"type": "window_open"` anywhere else is still an old event name.
 */
bool OnlyHookNames(const std::string& line, const std::regex& quoted) {
    bool found = false;
    for (auto match = std::sregex_iterator(line.begin(), line.end(), quoted);
         match != std::sregex_iterator(); ++match) {
        found = true;
        if (!match::modload::IsKnownHookName((*match)[2].str())) return false;
    }
    return found;
}

/**
 * @brief The allowlist of files that are hook tables rather than emitters.
 *
 * Both files name every hook by design: the catalogue itself and the test that
 * pins its contract. This is the whole exemption; every other scanned file
 * stays as strict as before, so emitting a hook name as a wire event there is
 * still reported.
 */
bool IsHookTable(const fs::path& relative) {
    const std::string path = relative.generic_string();
    return path == "src/match/modload/event_catalogue.cpp"
           || path == "tests/unit/event_catalogue_test.cpp";
}

struct Finding {
    std::string where;
    std::string text;
};

std::vector<Finding> Scan(const fs::path& root) {
    REQUIRE_FALSE(root.empty());
    const std::string names = Alternation(OldEventNames());
    const std::regex quoted("([\"'`])(" + names + ")\\1");
    const std::regex yaml_key("^\\s*(" + names + "):");
    const std::string seq = std::string("s") + "eq";
    const std::regex old_field_quoted("\"" + seq + "\"");
    const std::regex old_field_member("\\b(env|envelope|entry|packet|frame|data)\\.(" + seq + ")\\b");
    const std::regex old_field_yaml("^\\s*" + seq + ":|required: \\[" + seq + "[,\\]]");
    const std::regex old_alias_table("kEvent" + std::string("Alias"));

    std::vector<Finding> findings;
    const std::vector<std::string> roots = {
        "src", "include", "tests", "contract", "mods", "frontend/src",
        "README.md", "BUILD.md"};
    for (const std::string& entry : roots) {
        const fs::path start = root / entry;
        std::error_code error;
        if (!fs::exists(start, error)) continue;
        std::vector<fs::path> files;
        if (fs::is_regular_file(start, error)) {
            files.push_back(start);
        } else {
            for (const auto& item : fs::recursive_directory_iterator(start)) {
                if (item.is_regular_file()) files.push_back(item.path());
            }
        }
        for (const fs::path& file : files) {
            const fs::path relative = fs::relative(file, root);
            if (IsExcluded(relative) || !IsScannedFile(file)) continue;
            std::ifstream input(file);
            std::string line;
            int number = 0;
            while (std::getline(input, line)) {
                ++number;
                const bool hook =
                    IsHookLine(relative, line)
                    || (IsHookTable(relative) && OnlyHookNames(line, quoted));
                const bool is_yaml = file.extension() == ".yaml";
                bool hit = std::regex_search(line, old_alias_table);
                if (!hook) {
                    hit = hit || std::regex_search(line, quoted)
                          || (is_yaml && std::regex_search(line, yaml_key));
                }
                hit = hit || std::regex_search(line, old_field_quoted);
                hit = hit || (is_yaml
                              && std::regex_search(line, old_field_yaml));
                hit = hit || (file.extension() == ".ts"
                              && std::regex_search(line, old_field_member));
                if (hit) {
                    findings.push_back(
                        {relative.string() + ":" + std::to_string(number),
                         line});
                }
            }
        }
    }
    return findings;
}

}  // namespace

TEST_CASE("guard: no old event name or old envelope field in the sources") {
    const fs::path root = ProjectRoot();
    REQUIRE_FALSE(root.empty());
    const std::vector<Finding> findings = Scan(root);
    std::ostringstream report;
    for (std::size_t index = 0; index < findings.size() && index < 40;
         ++index) {
        report << findings[index].where << ": " << findings[index].text << "\n";
    }
    INFO(findings.size() << " old names remain:\n" << report.str());
    CHECK(findings.empty());
}

TEST_CASE("guard: the scan finds a planted old name") {
    const std::string names = Alternation(OldEventNames());
    const std::regex quoted("([\"'`])(" + names + ")\\1");
    CHECK(std::regex_search("Emit(\"" + OldEventNames()[0] + "\", body);",
                            quoted));
    CHECK_FALSE(std::regex_search("Emit(\"window_opened\", body);", quoted));
    CHECK_FALSE(std::regex_search("Emit(\"placement_set\", body);", quoted));
    CHECK_FALSE(std::regex_search("\"outcome_rolled\"", quoted));
}

TEST_CASE("guard: the scan reports a hook name emitted as an event") {
    const fs::path root =
        fs::temp_directory_path() / "uni-old-event-names-guard-planted";
    std::error_code error;
    fs::remove_all(root, error);
    fs::create_directories(root / "src" / "match" / "modload", error);
    const std::string hook_name = OldEventNames()[0];
    {
        std::ofstream emitter(root / "src" / "planted.cpp");
        emitter << "Emit(\"" << hook_name << "\", body);\n";
        std::ofstream packet(root / "src" / "planted.json");
        packet << "{\"type\": \"" << hook_name << "\"}\n";
        // INFO: the allowlisted hook table names the same token and must stay
        //       silent, so the report below proves the exemption does not leak.
        std::ofstream catalogue(
            root / "src" / "match" / "modload" / "event_catalogue.cpp");
        catalogue << "{\"" << hook_name << "\", {}},\n";
    }
    const std::vector<Finding> findings = Scan(root);
    fs::remove_all(root, error);
    REQUIRE(findings.size() == 2);
    std::set<std::string> reported;
    for (const Finding& finding : findings) {
        reported.insert(finding.where.substr(0, finding.where.rfind(':')));
    }
    CHECK(reported == std::set<std::string>{"src/planted.cpp",
                                            "src/planted.json"});
}
