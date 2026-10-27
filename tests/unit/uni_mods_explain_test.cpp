#include <doctest/doctest.h>

#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

#include <common/env.hpp>
#include <uni_mods/explain.hpp>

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

std::string Fixture(const std::string& name) {
    return (ProjectRoot() / "tests" / "fixtures" / "card_schema" / name)
        .generic_string();
}

void PointAtSchemas() {
    Env::SetEnv("UNI_SCHEMA_DIR",
                (ProjectRoot() / "contract" / "schemas").generic_string());
}

struct RunResult {
    int code = 0;
    std::string out;
    std::string err;
};

RunResult Run(const std::vector<std::string>& args) {
    PointAtSchemas();
    std::ostringstream out;
    std::ostringstream err;
    const int code = uni_mods::RunExplain(args, out, err);
    return RunResult{code, out.str(), err.str()};
}

bool Contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

}  // namespace

TEST_SUITE("uni_mods explain") {

TEST_CASE("explain_mod_prints_the_manifest") {
    const RunResult result =
        Run({"explain", "mod", "uni", "--mods-root", Fixture("clean")});

    CHECK(result.code == 0);
    CHECK(result.err.empty());
    CHECK(result.out.starts_with("mod uni\n"));
    CHECK(Contains(result.out, "  name: U\n"));
    CHECK(Contains(result.out, "  version: 1.0.0\n"));
    CHECK(Contains(result.out, "  setting count_wild: int = 4\n"));
    CHECK(Contains(result.out, "  decks: uni:mini\n"));
    CHECK(Contains(result.out, "  attributes: "));
    CHECK(Contains(result.out, "  properties: "));
}

TEST_CASE("explain_deck_prints_the_expanded_cards") {
    const RunResult result =
        Run({"explain", "deck", "uni:mini", "--mods-root", Fixture("clean")});

    CHECK(result.code == 0);
    CHECK(result.err.empty());
    CHECK(result.out.starts_with("deck uni:mini (8 cards)\n"));
    CHECK(Contains(result.out, "  uni:wild x 4\n"));
    CHECK(Contains(result.out, "  uni:red_0 x 1\n"));
}

TEST_CASE("explain_kind_prints_the_declaration") {
    const RunResult result = Run(
        {"explain", "kind", "uni:numbered", "--mods-root", Fixture("clean")});

    CHECK(result.code == 0);
    CHECK(result.err.empty());
    CHECK(result.out.starts_with("kind uni:numbered\n"));
    CHECK(Contains(result.out, "  slots: color=uni:color value=uni:value\n"));
    CHECK(Contains(result.out, "  identifier_format: {color}_{value}\n"));
    CHECK(Contains(result.out, "  cards: 4\n"));
}

TEST_CASE("explain_rule_prints_the_body") {
    const std::string mods = (ProjectRoot() / "mods").generic_string();
    const RunResult result =
        Run({"explain", "rule", "uni:skip_play", "--mods-root", mods});

    CHECK(result.code == 0);
    CHECK(result.out.starts_with("rule uni:skip_play\n"));
    CHECK(Contains(result.out, "  event: after:play\n"));
    CHECK(Contains(result.out, "  when: has_tag($played, 'skip')\n"));
    CHECK(Contains(result.out, "  steps: 1\n"));
    CHECK(Contains(result.out, "  body:\n"));
}

TEST_CASE("explain_unknown_kind_suggests_a_candidate") {
    const RunResult result = Run(
        {"explain", "kind", "uni:numberd", "--mods-root", Fixture("clean")});

    CHECK(result.code == 1);
    CHECK(result.out.empty());
    CHECK(result.err ==
          Fixture("clean") +
              "#/: unknown kind \"uni:numberd\" (did you mean \"uni:numbered\")\n");
}

TEST_CASE("explain_refuses_broken_content") {
    const RunResult result =
        Run({"explain", "mod", "uni", "--mods-root", Fixture("broken")});

    CHECK(result.code == 1);
    CHECK(result.out.empty());
    CHECK(Contains(result.err, "unknown placeholder \"colour\""));
}

TEST_CASE("explain_usage_errors") {
    const char* kUsage =
        "usage: uni-mods explain <mod|deck|kind|rule> <identifier> "
        "[--mods-root <dir>]\n";

    const RunResult missing = Run({"explain", "mod"});
    CHECK(missing.code == 2);
    CHECK(missing.err == kUsage);

    const RunResult unknown_flag =
        Run({"explain", "mod", "uni", "--bogus", "x"});
    CHECK(unknown_flag.code == 2);
    CHECK(unknown_flag.err == std::string("unknown flag \"--bogus\"\n") + kUsage);

    const RunResult unknown_type =
        Run({"explain", "card", "uni:red_5", "--mods-root", Fixture("clean")});
    CHECK(unknown_type.code == 2);
    CHECK(Contains(unknown_type.err, "unknown explain type \"card\""));
}

}  // namespace
