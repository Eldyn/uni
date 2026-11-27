#include <doctest/doctest.h>

#include <match/modload/mod_loader.hpp>
#include <match/modload/semantic_validator.hpp>

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

/**
 * @file uni_content_test.cpp
 * @brief End-to-end content gate for the shipped `mods/` tree.
 *
 * Loads every mod folder through the ModLoader, asserts the scan is
 * clean, runs the SemanticValidator over each mod (checks 1-6, 8) and over
 * every declared deck as part of the full active mod set (checks 1-8). It
 * exists so `mods/` content is exercised by `ctest -R unit` and stays green
 * through the engine swap; it is additive and asserts nothing about the
 * legacy engine.
 */

namespace fs = std::filesystem;
using namespace match::modload;

namespace {

/* INFO: locate the project root (which holds `contract/schemas` and `mods`)
 *       by walking up from this file, so the test works regardless of the
 *       ctest working directory. Mirrors semantic_validator_test.cpp. */
fs::path ProjectRoot() {
    fs::path p(__FILE__);
    while (!p.empty()) {
        std::error_code ec;
        if (fs::is_directory(p / "contract" / "schemas", ec)) return p;
        fs::path parent = p.parent_path();
        if (parent == p) break;
        p = parent;
    }
    return {};
}

std::string FirstError(const std::vector<LoadError>& errors) {
    if (errors.empty()) return "";
    const LoadError& e = errors.front();
    return "[" + e.check + "] " + e.artifact + " " + e.path + ": " + e.message;
}

std::string JoinErrors(const std::vector<LoadError>& errors) {
    std::string joined;
    for (const auto& e : errors) {
        if (!joined.empty()) joined += " | ";
        joined += FirstError({e});
    }
    return joined;
}

}  // namespace

TEST_CASE("uni content: mods load and validate clean") {
    const fs::path root = ProjectRoot();
    REQUIRE_MESSAGE(!root.empty(), "could not locate the project root");

    LoadResult load = ScanModsDirectory((root / "mods").string());
    CHECK_MESSAGE(load.ok(),
                  "mod load failed: " << JoinErrors(load.errors));
    REQUIRE(load.ok());
    REQUIRE_FALSE(load.mods.empty());

    /* INFO: Content coverage: uni must declare the standard
     *       draw-debt status, accumulated by magnitude. */
    const LoadedMod* base_mod = nullptr;
    for (const auto& mod : load.mods) {
        if (mod.manifest.id == "uni") base_mod = &mod;
    }
    REQUIRE_MESSAGE(base_mod != nullptr, "uni mod not loaded");
    bool has_draw_debt = false;
    for (const auto& status : base_mod->statuses) {
        if (status.status_id == "uni:draw_debt") {
            has_draw_debt = true;
            CHECK(status.stack_policy == "accumulate");
        }
    }
    CHECK_MESSAGE(has_draw_debt, "uni:draw_debt status is not declared");

    /* INFO: Content coverage: uni ships the three play-legality
     *       restriction entries as data. They are delivered by a
     *       rule hook that runs `add_restriction`; collect every declared
     *       entry id and assert the full set is present with the expected
     *       deny condition keyword. */
    std::map<std::string, std::string> declared_restrictions;
    for (const auto& rule : base_mod->rules) {
        for (const auto& hook : rule.hooks) {
            for (const auto& node : hook.graph.nodes) {
                if (!node.is_object() || !node.contains("op")
                    || !node["op"].is_string()
                    || node["op"].get<std::string>() != "add_restriction") {
                    continue;
                }
                const auto args = node.find("args");
                if (args == node.end() || !args->is_object()) continue;
                const auto entry = args->find("entry_def");
                if (entry == args->end() || !entry->is_object()) continue;
                const auto id = entry->find("id");
                const auto condition = entry->find("condition");
                if (id == entry->end() || !id->is_string()
                    || condition == entry->end() || !condition->is_object()
                    || condition->size() != 1) {
                    continue;
                }
                declared_restrictions[id->get<std::string>()] =
                    condition->begin().key();
            }
        }
    }
    CHECK(declared_restrictions.size() == 3);
    CHECK(declared_restrictions["uni:turn_order"]
          == "plays_out_of_turn");
    CHECK(declared_restrictions["uni:match_type_or_value"]
          == "none_of");
    CHECK(declared_restrictions["uni:must_own_card"]
          == "plays_unowned");

    const SemanticValidator validator((root / "contract" / "schemas").string());

    const ModSchemaLookup lookup = LookupModSchemas(load.mods);
    for (const auto& mod : load.mods) {
        const std::vector<LoadError> errors = validator.ValidateMod(mod, &lookup);
        CHECK_MESSAGE(errors.empty(),
                      "mod '" << mod.manifest.id << "': "
                              << JoinErrors(errors));
    }

    /* INFO: checks 3/4/7/8 only run in match-set mode, so every declared deck
     *       must be validated against the whole loaded set, not just its mod. */
    std::size_t decks_checked = 0;
    for (const auto& mod : load.mods) {
        for (const auto& deck : mod.decks) {
            ++decks_checked;
            const std::vector<LoadError> errors =
                validator.ValidateMatchSet(load.mods, deck);
            CHECK_MESSAGE(errors.empty(),
                          "deck '" << deck.deck_id << "': "
                                   << JoinErrors(errors));
        }
    }
    CHECK_MESSAGE(decks_checked >= 1, "no decks were found under mods/");
}

TEST_CASE("uni content: migrated rules replace the shipped kind behaviors") {
    const fs::path root = ProjectRoot();
    REQUIRE_MESSAGE(!root.empty(), "could not locate the project root");

    LoadResult load = ScanModsDirectory((root / "mods").string());
    REQUIRE_MESSAGE(load.ok(), "mod load failed: " << JoinErrors(load.errors));

    auto find_mod = [&](const std::string& id) -> const LoadedMod* {
        for (const auto& mod : load.mods) {
            if (mod.manifest.id == id) return &mod;
        }
        return nullptr;
    };
    auto find_rule = [](const LoadedMod& mod,
                        const std::string& id) -> const RuleDef* {
        for (const auto& rule : mod.rules) {
            if (rule.rule_id == id) return &rule;
        }
        return nullptr;
    };
    auto steps_of = [](const RuleDef& rule) -> const nlohmann::json& {
        return rule.raw.at("steps");
    };

    const char* kRuleMods[] = {"draw_stacking", "force_play", "jump_in",
                               "no_bluffing", "progressive", "seven_zero"};
    for (const char* id : kRuleMods) {
        const LoadedMod* mod = find_mod(id);
        REQUIRE_MESSAGE(mod != nullptr, "rule mod '" << id << "' not loaded");
        CHECK_MESSAGE(mod->cards.empty(),
                      "rule mod '" << id << "' must not ship cards");
        CHECK_MESSAGE(!mod->rules.empty(),
                      "rule mod '" << id << "' declares no rules");
    }

    /* INFO: no kind keeps a behavior graph; every shipped card is data only
     *       and the behaviors now live in rules. */
    for (const auto& mod : load.mods) {
        for (const auto& card : mod.cards) {
            CHECK_MESSAGE(card.behaviors.empty(),
                          "card '" << card.kind_id
                                   << "' still carries a behavior graph");
        }
    }

    const LoadedMod* uni = find_mod("uni");
    REQUIRE(uni != nullptr);

    const RuleDef* wild = find_rule(*uni, "uni:wild_choose_color");
    REQUIRE(wild != nullptr);
    CHECK(wild->raw.at("when").get<std::string>().find("wild")
          != std::string::npos);
    CHECK(steps_of(*wild).size() == 2);
    CHECK(steps_of(*wild)[0].contains("prompt"));
    CHECK(steps_of(*wild)[0]["prompt"]["kind"] == "choose_color");
    CHECK(steps_of(*wild)[1].contains("set"));
    CHECK(steps_of(*wild)[1]["set"].get<std::string>()
              .find("@match.uni:active_color = $pick_color")
          != std::string::npos);

    const RuleDef* draw4 = find_rule(*uni, "uni:wild_draw4_penalty");
    REQUIRE(draw4 != nullptr);
    bool draw4_tagged = false;
    for (const std::string& tag : draw4->tags) {
        if (tag == "uni:draw_penalty") draw4_tagged = true;
    }
    CHECK(draw4_tagged);
    CHECK(draw4->raw.at("when").get<std::string>()
              .find("uni:wild_draw4") != std::string::npos);
    const auto& draw4_if = steps_of(*draw4)[2]["if"];
    CHECK(draw4_if["then"][0].contains("draw_cards"));
    CHECK(draw4_if["then"][0]["draw_cards"]["count"] == 4);
    CHECK(draw4_if["then"][1].contains("skip_turn"));

    const RuleDef* draw2 = find_rule(*uni, "uni:draw2_penalty");
    REQUIRE(draw2 != nullptr);
    const auto& draw2_if = steps_of(*draw2)[0]["if"];
    CHECK(draw2_if["then"][0]["draw_cards"]["count"] == 2);
    CHECK(draw2_if["then"][1].contains("skip_turn"));

    const RuleDef* skip = find_rule(*uni, "uni:skip_play");
    REQUIRE(skip != nullptr);
    CHECK(steps_of(*skip)[0].contains("skip_turn"));

    const RuleDef* reverse = find_rule(*uni, "uni:reverse_play");
    REQUIRE(reverse != nullptr);
    const auto& reverse_if = steps_of(*reverse)[0]["if"];
    CHECK(reverse_if["when"].get<std::string>().find("count(@all) == 2")
          != std::string::npos);
    CHECK(reverse_if["then"][0].contains("reverse_direction"));
    CHECK(reverse_if["then"][1].contains("advance_turn"));
    CHECK(reverse_if["else"][0].contains("reverse_direction"));

    /* INFO: jump_in rescues the uni out-of-turn deny with an allow entry and
     *       opens a kinded 800 ms hold window for identical cards. */
    const LoadedMod* jump = find_mod("jump_in");
    REQUIRE(jump != nullptr);
    const RuleDef* jump_start = find_rule(*jump, "jump_in:jump_in");
    REQUIRE(jump_start != nullptr);
    CHECK(steps_of(*jump_start)[0]["add_restriction"]["entry"]["id"]
          == "jump_in:identical_out_of_turn");
    const RuleDef* jump_window = find_rule(*jump, "jump_in:window");
    REQUIRE(jump_window != nullptr);
    const auto& jw = steps_of(*jump_window)[0]["open_window"];
    CHECK(jw["responders"] == "@others");
    CHECK(jw["kind"] == "jump_in");
    CHECK(jw["duration_ms"] == 800);
    CHECK(jw["hold_turn"] == true);
    CHECK(jw["accepts"].get<std::string>().find("@match.top.kind")
          != std::string::npos);
    CHECK(jw["if_someone_responds"][0].contains("redirect_turn"));
    CHECK(jw["if_nobody_responds"][0]["emit_signal"]["name"]
          == "jump_in:no_jump");

    /* INFO: reverse_deflection keeps its legacy response predicate, declares
     *       deflection and re-opens the window with the environment duration. */
    const LoadedMod* deflection = find_mod("reverse_deflection");
    REQUIRE(deflection != nullptr);
    const RuleDef* deflect_window =
        find_rule(*deflection, "reverse_deflection:window");
    REQUIRE(deflect_window != nullptr);
    const auto& dw = steps_of(*deflect_window)[0]["open_window"];
    CHECK(dw["responders"] == "@next");
    CHECK(dw["kind"] == "reverse_deflection");
    CHECK(dw["deflect"] == true);
    CHECK(dw["reopen"] == true);
    CHECK_FALSE(dw.contains("duration_ms"));
    CHECK(dw["respond_with"]["any_tag"][0] == "reverse");

    /* INFO: draw_stacking is one after:play rule with a @next window, no
     *       duration override, and a default route that draws the debt, clears
     *       it and skips the victim. One canonical mutation removes the uni
     *       immediate draw+skip body. */
    const LoadedMod* stacking = find_mod("draw_stacking");
    REQUIRE(stacking != nullptr);
    const RuleDef* stack_window =
        find_rule(*stacking, "draw_stacking:stack_penalty");
    REQUIRE(stack_window != nullptr);
    const auto& stack_steps = steps_of(*stack_window);
    const auto& record = stack_steps[0]["gather_status"];
    CHECK(record["status"] == "uni:draw_debt");
    CHECK(record["into"] == "@next");
    CHECK(record["add"] == "$played.uni:draw_penalty");
    const auto& sw = stack_steps[1]["open_window"];
    CHECK(sw["responders"] == "@next");
    CHECK(sw["reopen"] == true);
    CHECK_FALSE(sw.contains("duration_ms"));
    CHECK(sw["accepts"].get<std::string>().find("stackable")
          != std::string::npos);
    const auto& stack_default = sw["if_nobody_responds"][0]["if"];
    CHECK(stack_default["when"].get<std::string>().find("status_magnitude")
          != std::string::npos);
    CHECK(stack_default["then"][0]["draw_cards"]["from_debt"] == true);
    CHECK(stack_default["then"][1]["remove_status"]["status"]
          == "uni:draw_debt");
    // INFO: paying the debt ends the turn in the engine; the mod carries no
    //       separate skip that could serve it twice.
    REQUIRE(stack_default["then"].size() == 2);
    for (const auto& step : stack_default["then"]) {
        CHECK_FALSE(step.contains("skip_turn"));
    }
    const auto& stack_response = sw["if_someone_responds"][0]["gather_status"];
    CHECK(stack_response["into"] == "next_seat($responder)");
    CHECK(stack_response["add"] == "$response.uni:draw_penalty");
    CHECK(sw["if_someone_responds"][1]["redirect_turn"]["target"]
          == "$responder");
    REQUIRE(stacking->mutations.size() == 1);
    CHECK(stacking->mutations.front().mutation_id
          == "draw_stacking:debt_not_draw");
    CHECK(stacking->mutations.front().step_verb.has_value());
    CHECK(*stacking->mutations.front().step_verb == "if");

    const LoadedMod* seven = find_mod("seven_zero");
    REQUIRE(seven != nullptr);
    REQUIRE(seven->rules.size() == 1);
    const auto& seven_steps = steps_of(seven->rules.front());
    CHECK(seven->rules.front().raw.at("when").get<std::string>()
              .find("seven") != std::string::npos);
    CHECK(seven_steps[0]["if"]["then"][0]["prompt"]["kind"]
          == "choose_player");
    CHECK(seven_steps[0]["if"]["then"][1]["swap_hands"]["b"]
          == "$pick_partner");
    CHECK(seven_steps[0]["if"]["else"][0]["if"]["then"][0]
          .contains("pass_hands"));

    const LoadedMod* force = find_mod("force_play");
    REQUIRE(force != nullptr);
    REQUIRE(force->rules.size() == 1);
    const auto& force_if = steps_of(force->rules.front())[0]["if"];
    CHECK(force_if["when"].get<std::string>().find("until_playable")
          != std::string::npos);
    CHECK(force_if["then"][0]["if"]["when"] == "playable($card)");
    CHECK(force_if["then"][0]["if"]["then"][0]["emit_event"]["event"]
          == "force_play:forced_play");
    CHECK(force_if["then"][0]["if"]["then"][1]["play_card"]["card"]
          == "$card");
    CHECK(force_if["else"][0]["emit_signal"]["name"]
          == "force_play:effect_draw");

    const LoadedMod* progressive = find_mod("progressive");
    REQUIRE(progressive != nullptr);
    REQUIRE(progressive->rules.size() == 1);
    CHECK(progressive->rules.front().raw.at("when") == "$cause == 'action'");
    const auto& prog_if = steps_of(progressive->rules.front())[0]["if"];
    CHECK(prog_if["when"] == "playable($card)");
    CHECK(prog_if["else"][0]["draw_until_playable"]["target"] == "@self");
    CHECK(prog_if["else"][1]["emit_event"]["event"]
          == "progressive:drawn_until_playable");

    const LoadedMod* rebound = find_mod("rebound");
    REQUIRE(rebound != nullptr);
    REQUIRE(rebound->rules.size() == 1);
    CHECK(rebound->rules.front().raw.at("when").get<std::string>()
              .find("uni:yellow_draw2") != std::string::npos);
    CHECK(steps_of(rebound->rules.front())[0].contains("reverse_direction"));

    /* INFO: jump_in, no_bluffing and draw_stacking keep their allow/deny
     *       restriction entries. */
    std::map<std::string, std::string> entries;
    for (const auto& mod : load.mods) {
        for (const auto& rule : mod.rules) {
            for (const auto& node : rule.hooks.front().graph.nodes) {
                if (!node.is_object() || node.value("op", "")
                    != "add_restriction") {
                    continue;
                }
                const auto args = node.find("args");
                const auto entry = args->find("entry_def");
                entries[(*entry)["id"].get<std::string>()] =
                    (*entry)["condition"].begin().key();
            }
        }
    }
    CHECK(entries["jump_in:identical_out_of_turn"]
          == "plays_identical_out_of_turn");
    CHECK(entries["no_bluffing:drawn_four"] == "all_of");
    CHECK(entries["draw_stacking:stackable_response"]
          == "plays_stack_response");
    CHECK(entries["reverse_deflection:reverse_response"] == "all_of");
}

TEST_CASE("uni content: every shipped cue is named by a binding") {
    const fs::path root = ProjectRoot();
    REQUIRE_MESSAGE(!root.empty(), "could not locate the project root");

    LoadResult load = ScanModsDirectory((root / "mods").string());
    REQUIRE_MESSAGE(load.ok(), "mod load failed: " << JoinErrors(load.errors));

    const LoadedMod* uni = nullptr;
    for (const auto& mod : load.mods) {
        if (mod.manifest.id == "uni") uni = &mod;
    }
    REQUIRE_MESSAGE(uni != nullptr, "uni mod not loaded");

    std::set<std::string> cues;
    for (const auto& bundle : uni->assets) {
        for (const auto& cue : bundle.sounds) cues.insert(cue.id);
    }
    CHECK_MESSAGE(cues.size() == 7, "expected seven shipped cues");

    std::set<std::string> referenced;
    for (const auto& binding : uni->bindings) {
        for (const auto& binding_case : binding.cases) {
            for (const auto& sound : binding_case.sounds) {
                referenced.insert(sound.sound);
            }
        }
    }
    for (const std::string& cue : cues) {
        CHECK_MESSAGE(referenced.count(cue) >= 1,
                      "cue '" << cue << "' is an orphan");
    }

    const SemanticValidator validator((root / "contract" / "schemas").string());
    for (const auto& warning : validator.WarningsOf(*uni)) {
        CHECK_MESSAGE(warning.check != "asset.sound.orphan",
                      "cue warned as orphan: " << warning.message);
    }
}
