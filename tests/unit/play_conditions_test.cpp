#include <doctest/doctest.h>

#include <match/modload/play_conditions.hpp>
#include <match/modload/semantic_validator.hpp>
#include <match/modload/vocabulary.hpp>

#include <nlohmann/json.hpp>

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

using match::modload::CardDef;
using match::modload::ConditionCatalog;
using match::modload::EvaluatePlayCondition;
using match::modload::EvaluatePlayRestrictions;
using match::modload::LoadedMod;
using match::modload::PlayAttempt;
using match::modload::PlayCardFacts;
using match::modload::PlayCardLookup;
using match::modload::PlayConditionMatcher;
using match::modload::RestrictionEntry;
using match::modload::SemanticValidator;

using nlohmann::json;

namespace {

json Cond(const std::string& keyword, json args = json::object()) {
    return json{{keyword, std::move(args)}};
}

/** @brief The shipped `uni:match_type_or_value` deny, expressed in data. */
json MismatchCondition() {
    return json{{"none_of", json::array({Cond("plays_tag", {{"tag", "wild"}}),
                                         Cond("plays_matches_active"),
                                         Cond("plays_matches_top")})}};
}

/** @brief The shipped no-bluffing deny condition, expressed in data. */
json NoBluffingCondition() {
    return json{{"all_of",
                 json::array({Cond("in_turn"),
                              Cond("plays_value", {{"value", "jolly_draw4"}}),
                              Cond("holds_active_color")})}};
}

/** Synthetic content table for the predicates under test. */
PlayCardLookup Lookup() {
    return [](const std::string& kind, PlayCardFacts& out) {
        if (kind == "uni:red_5") {
            out = {"red", "5", {"colored", "red"}};
            return true;
        }
        if (kind == "uni:red_7") {
            out = {"red", "7", {"colored", "red", "seven"}};
            return true;
        }
        if (kind == "uni:blue_5") {
            out = {"blue", "5", {"colored", "blue"}};
            return true;
        }
        if (kind == "uni:blue_7") {
            out = {"blue", "7", {"colored", "blue"}};
            return true;
        }
        if (kind == "uni:green_7") {
            out = {"green", "7", {"colored", "green"}};
            return true;
        }
        if (kind == "uni:white_wild4") {
            out = {"white", "jolly_draw4", {"wild", "wild_draw4", "stackable"}};
            return true;
        }
        if (kind == "uni:red_plus2") {
            out = {"red", "+2", {"draw_penalty", "stackable"}};
            return true;
        }
        if (kind == "uni:blue_plus2") {
            out = {"blue", "+2", {"draw_penalty", "stackable"}};
            return true;
        }
        if (kind == "uni:green_5") {
            out = {"green", "5", {"colored", "green"}};
            return true;
        }
        if (kind == "uni:blue_reverse") {
            out = {"blue", "reverse", {"action", "reverse", "uni:reverse"}};
            return true;
        }
        if (kind == "uni:red_reverse") {
            out = {"red", "reverse", {"action", "reverse", "uni:reverse"}};
            return true;
        }
        return false;
    };
}

PlayAttempt Attempt(const std::string& kind,
                    bool in_turn,
                    const std::string& active = "",
                    const std::string& top = "",
                    std::vector<std::string> hand = {}) {
    PlayAttempt attempt;
    attempt.player = "p1";
    attempt.card_kind = kind;
    attempt.in_turn = in_turn;
    attempt.context = json::object();
    if (!active.empty()) attempt.context["active_type"] = active;
    if (!top.empty()) attempt.context["top_kind"] = top;
    if (!hand.empty()) attempt.context["hand"] = std::move(hand);
    return attempt;
}

// --- validator harness (mirrors semantic_validator_test's minimal mod) ------

std::string SchemaDir() {
    fs::path p(__FILE__);
    while (!p.empty()) {
        std::error_code ec;
        fs::path cand = p / "contract" / "schemas";
        if (fs::is_directory(cand, ec)) return cand.string();
        fs::path parent = p.parent_path();
        if (parent == p) break;
        p = parent;
    }
    return {};
}

bool HasCheck(const std::vector<match::modload::LoadError>& errors,
              const std::string& check) {
    for (const auto& e : errors) {
        if (e.check == check) return true;
    }
    return false;
}

/** @brief A schema-valid one-card mod whose play hook carries `condition`. */
LoadedMod PlayMod(const json& condition) {
    LoadedMod mod;
    mod.folder = "alpha";
    mod.path = "/tmp/uni_play_conditions/alpha";
    mod.manifest.id = "alpha";
    mod.manifest.name = "Alpha";
    mod.manifest.version = "1.0.0";
    mod.manifest.raw = {{"identifier", "alpha"},
                        {"name", "Alpha"},
                        {"version", "1.0.0"}};
    CardDef card;
    card.id = "c1";
    card.namespace_id = "alpha";
    card.kind_id = "alpha:c1";
    card.title = "C1";
    card.raw = {{"id", "c1"},
                {"title", "C1"},
                {"face",
                 {{"kind", "text"}, {"color", "red"}, {"label", "1"}}},
                {"tags", json::array({"stackable"})}};
    card.tags = {"stackable"};
    match::modload::BehaviorEntry be;
    be.hook = "on_play";
    be.phase = "after";
    be.where = condition;
    const json node = {
        {"id", "n1"}, {"op", "advance_turn"}, {"args", json::object()}};
    be.graph.raw = json{{"nodes", json::array({node})}};
    be.graph.nodes = be.graph.raw["nodes"];
    card.behaviors.push_back(be);
    card.raw["behavior"] = json{{"on_play", be.graph.raw}};
    mod.cards.push_back(card);
    return mod;
}

}  // namespace

// --- turn context ----------------------------------------------------------

TEST_CASE("play_conditions: in_turn and plays_out_of_turn") {
    PlayConditionMatcher matcher(Lookup());
    const PlayAttempt in = Attempt("uni:red_5", true);
    const PlayAttempt out = Attempt("uni:red_5", false);
    CHECK(matcher(Cond("in_turn"), in));
    CHECK_FALSE(matcher(Cond("in_turn"), out));
    CHECK(matcher(Cond("plays_out_of_turn"), out));
    CHECK_FALSE(matcher(Cond("plays_out_of_turn"), in));
}

TEST_CASE("play_conditions: responding is true only while answering a window") {
    PlayConditionMatcher matcher(Lookup());
    PlayAttempt answering = Attempt("uni:red_5", false);
    answering.responding = true;
    CHECK(matcher(Cond("responding"), answering));
    CHECK_FALSE(matcher(Cond("responding"), Attempt("uni:red_5", true)));
    CHECK_FALSE(EvaluatePlayCondition(Cond("responding"), nullptr, Lookup()));
}

TEST_CASE("play_conditions: a reverse response composes responding, tag and colour") {
    PlayConditionMatcher matcher(Lookup());
    const json reverse_response = json{
        {"all_of", json::array({Cond("responding"),
                                Cond("plays_tag", {{"tag", "uni:reverse"}}),
                                Cond("plays_matches_active")})}};
    PlayAttempt matching = Attempt("uni:blue_reverse", false, "blue");
    matching.responding = true;
    CHECK(matcher(reverse_response, matching));

    PlayAttempt wrong_colour = Attempt("uni:red_reverse", false, "blue");
    wrong_colour.responding = true;
    CHECK_FALSE(matcher(reverse_response, wrong_colour));
    CHECK_FALSE(matcher(reverse_response, Attempt("uni:blue_reverse", false, "blue")));
    PlayAttempt not_reverse = Attempt("uni:blue_5", false, "blue");
    not_reverse.responding = true;
    CHECK_FALSE(matcher(reverse_response, not_reverse));
}

TEST_CASE("play_conditions: all_of, any_of and none_of compose") {
    PlayConditionMatcher matcher(Lookup());
    const json both = json{
        {"all_of", json::array({Cond("in_turn"),
                                Cond("plays_value", {{"value", "5"}})})}};
    CHECK(matcher(both, Attempt("uni:red_5", true)));
    CHECK_FALSE(matcher(both, Attempt("uni:red_5", false)));
    CHECK_FALSE(matcher(both, Attempt("uni:blue_7", true)));

    const json either = json{
        {"any_of", json::array({Cond("plays_out_of_turn"),
                                Cond("owns_card")})}};
    CHECK(matcher(either, Attempt("uni:red_5", false)));
    CHECK(matcher(either, Attempt("uni:red_5", true, "", "", {"uni:red_5"})));
    CHECK_FALSE(matcher(either, Attempt("uni:blue_5", true)));

    const json none = json{
        {"none_of", json::array({Cond("plays_out_of_turn")})}};
    CHECK(matcher(none, Attempt("uni:red_5", true)));
    CHECK_FALSE(matcher(none, Attempt("uni:red_5", false)));
}

TEST_CASE("play_conditions: holds_active_color reads the acting hand") {
    PlayConditionMatcher matcher(Lookup());
    CHECK(matcher(Cond("holds_active_color"),
                  Attempt("uni:white_wild4", true, "red", "",
                          {"uni:red_5"})));
    CHECK_FALSE(matcher(Cond("holds_active_color"),
                        Attempt("uni:white_wild4", true, "red", "",
                                {"uni:blue_5"})));
    CHECK_FALSE(matcher(Cond("holds_active_color"),
                        Attempt("uni:white_wild4", true)));
    CHECK_FALSE(matcher(Cond("holds_active_color"),
                        Attempt("uni:white_wild4", true, "red")));
    const PlayAttempt attempt = Attempt("uni:white_wild4", true, "red");
    CHECK_FALSE(EvaluatePlayCondition(Cond("holds_active_color"), &attempt,
                                      PlayCardLookup{}));
}

// --- match predicates ------------------------------------------------------

TEST_CASE("play_conditions: plays_matches_active") {
    PlayConditionMatcher matcher(Lookup());
    CHECK(matcher(Cond("plays_matches_active"),
                  Attempt("uni:red_5", true, "red")));
    CHECK_FALSE(matcher(Cond("plays_matches_active"),
                        Attempt("uni:blue_5", true, "red")));
    CHECK_FALSE(matcher(Cond("plays_matches_active"),
                        Attempt("uni:red_5", true)));
    // INFO: wild (white) never matches a colour.
    CHECK_FALSE(matcher(Cond("plays_matches_active"),
                        Attempt("uni:white_wild4", true, "red")));
}

TEST_CASE("play_conditions: plays_matches_top") {
    PlayConditionMatcher matcher(Lookup());
    CHECK(matcher(Cond("plays_matches_top"),
                  Attempt("uni:red_5", true, "blue", "uni:red_5")));
    // INFO: same value, different colour still matches the top by value.
    CHECK(matcher(Cond("plays_matches_top"),
                  Attempt("uni:blue_5", true, "red", "uni:red_5")));
    CHECK_FALSE(matcher(
        Cond("plays_matches_top"),
        Attempt("uni:green_7", true, "red", "uni:red_5")));
    CHECK_FALSE(matcher(Cond("plays_matches_top"),
                        Attempt("uni:red_5", true, "red")));
}

TEST_CASE("play_conditions: the match_type_or_value deny mirrors StandardRule") {
    PlayConditionMatcher matcher(Lookup());
    // matches active colour -> legal.
    CHECK_FALSE(matcher(MismatchCondition(),
                        Attempt("uni:red_5", true, "red",
                                "uni:blue_7")));
    // matches top value -> legal.
    CHECK_FALSE(matcher(MismatchCondition(),
                        Attempt("uni:red_5", true, "blue",
                                "uni:red_5")));
    // neither -> mismatch.
    CHECK(matcher(MismatchCondition(),
                  Attempt("uni:blue_5", true, "red",
                          "uni:green_7")));
    // wild is always legal.
    CHECK_FALSE(matcher(MismatchCondition(),
                        Attempt("uni:white_wild4", true, "red",
                                "uni:green_7")));
    // empty discard + non-wild, non-active -> mismatch.
    CHECK(matcher(MismatchCondition(), Attempt("uni:blue_5", true)));
    CHECK_FALSE(matcher(MismatchCondition(),
                        Attempt("uni:blue_5", true, "blue")));
}

TEST_CASE("play_conditions: plays_identical_to_top mirrors jump_in") {
    PlayConditionMatcher matcher(Lookup());
    CHECK(matcher(Cond("plays_identical_to_top"),
                  Attempt("uni:red_7", false, "red", "uni:red_7")));
    // same value, different colour -> not identical.
    CHECK_FALSE(matcher(Cond("plays_identical_to_top"),
                        Attempt("uni:blue_7", false, "", "uni:red_7")));
    // same colour, different value -> not identical.
    CHECK_FALSE(matcher(Cond("plays_identical_to_top"),
                        Attempt("uni:red_5", false, "", "uni:red_7")));
    // empty discard.
    CHECK_FALSE(matcher(Cond("plays_identical_to_top"),
                        Attempt("uni:red_7", false)));
}

TEST_CASE("play_conditions: plays_identical_out_of_turn is the jump-in form") {
    PlayConditionMatcher matcher(Lookup());
    CHECK(matcher(Cond("plays_identical_out_of_turn"),
                  Attempt("uni:red_7", false, "red", "uni:red_7")));
    // INFO: an in-turn identical play is ordinary play, not a jump-in.
    CHECK_FALSE(matcher(Cond("plays_identical_out_of_turn"),
                        Attempt("uni:red_7", true, "red", "uni:red_7")));
    CHECK_FALSE(matcher(Cond("plays_identical_out_of_turn"),
                        Attempt("uni:red_5", false, "", "uni:red_7")));
}

// --- attempted-card identity -----------------------------------------------

TEST_CASE("play_conditions: plays_kind, tag, color and value") {
    PlayConditionMatcher matcher(Lookup());
    const PlayAttempt red5 = Attempt("uni:red_5", true);

    CHECK(matcher(Cond("plays_kind", {{"kind", "uni:red_5"}}), red5));
    CHECK(matcher(Cond("plays_kind", {{"kind", "red_5"}}), red5));
    CHECK_FALSE(matcher(Cond("plays_kind", {{"kind", "red_7"}}), red5));
    CHECK_FALSE(matcher(Cond("plays_kind", json::object()), red5));

    CHECK(matcher(Cond("plays_tag", {{"tag", "colored"}}), red5));
    CHECK_FALSE(matcher(Cond("plays_tag", {{"tag", "wild"}}), red5));
    CHECK_FALSE(matcher(Cond("plays_tag", json::object()), red5));

    CHECK(matcher(Cond("plays_color", {{"color", "red"}}), red5));
    CHECK_FALSE(matcher(Cond("plays_color", {{"color", "blue"}}), red5));
    CHECK_FALSE(matcher(Cond("plays_color", json::object()), red5));

    CHECK(matcher(Cond("plays_value", {{"value", "5"}}), red5));
    CHECK_FALSE(matcher(Cond("plays_value", {{"value", "7"}}), red5));
    CHECK_FALSE(matcher(Cond("plays_value", json::object()), red5));
}

// --- ownership -------------------------------------------------------------

// --- draw_stacking response --------------------------------------------------

TEST_CASE("play_conditions: plays_stack_response accepts mixed +2/+4") {
    PlayConditionMatcher matcher(Lookup());
    const json cond = Cond("plays_stack_response", {{"tag", "stackable"}});

    // INFO: draw-stacking stacks +2 and +4 on each other in any combination,
    //       so the response gate is the tag alone: a +4 answers a +2 top and
    //       a +2 answers a +4 top. Only a window response counts.
    PlayAttempt four_on_two =
        Attempt("uni:white_wild4", false, "red", "uni:red_plus2");
    four_on_two.responding = true;
    CHECK(matcher(cond, four_on_two));

    PlayAttempt two_on_four =
        Attempt("uni:blue_plus2", false, "red", "uni:white_wild4");
    two_on_four.responding = true;
    CHECK(matcher(cond, two_on_four));

    PlayAttempt same_value =
        Attempt("uni:red_plus2", false, "red", "uni:blue_plus2");
    same_value.responding = true;
    CHECK(matcher(cond, same_value));

    // Not answering a window: false even with the tag.
    const PlayAttempt in_turn_play =
        Attempt("uni:red_plus2", true, "red", "uni:blue_plus2");
    CHECK_FALSE(matcher(cond, in_turn_play));

    // A response card without the tag: false.
    PlayAttempt untagged =
        Attempt("uni:green_5", false, "green", "uni:blue_plus2");
    untagged.responding = true;
    CHECK_FALSE(matcher(cond, untagged));

    // A top without the tag (an ordinary card): false.
    PlayAttempt untagged_top =
        Attempt("uni:red_plus2", false, "red", "uni:green_5");
    untagged_top.responding = true;
    CHECK_FALSE(matcher(cond, untagged_top));
}

TEST_CASE("play_conditions: owns_card and plays_unowned") {
    PlayConditionMatcher matcher(Lookup());
    const PlayAttempt owns =
        Attempt("uni:red_5", true, "", "",
                {"uni:red_5", "uni:blue_5"});
    const PlayAttempt foreign =
        Attempt("uni:red_5", true, "", "", {"uni:blue_5"});
    const PlayAttempt unknown_hand = Attempt("uni:red_5", true);
    CHECK(matcher(Cond("owns_card"), owns));
    CHECK_FALSE(matcher(Cond("owns_card"), foreign));
    CHECK_FALSE(matcher(Cond("owns_card"), unknown_hand));
    CHECK_FALSE(matcher(Cond("plays_unowned"), owns));
    CHECK(matcher(Cond("plays_unowned"), foreign));
    // INFO: an unknown hand never denies (must_own_card fail-safe).
    CHECK_FALSE(matcher(Cond("plays_unowned"), unknown_hand));
}

// --- no_bluffing compound --------------------------------------------------

TEST_CASE("play_conditions: the composed no-bluffing condition") {
    PlayConditionMatcher matcher(Lookup());
    const json condition = NoBluffingCondition();
    // +4 while holding a card matching the active colour -> a bluff.
    CHECK(matcher(condition,
                  Attempt("uni:white_wild4", true, "red", "",
                          {"uni:red_5"})));
    // +4 while holding nothing of the active colour -> legal.
    CHECK_FALSE(matcher(condition,
                        Attempt("uni:white_wild4", true, "red", "",
                                {"uni:blue_5"})));
    // not the +4 at all.
    CHECK_FALSE(matcher(condition,
                        Attempt("uni:red_5", true, "red", "",
                                {"uni:red_7"})));
    // no active type / no hand -> false.
    CHECK_FALSE(matcher(condition,
                        Attempt("uni:white_wild4", true, "", "",
                                {"uni:red_5"})));
    CHECK_FALSE(matcher(condition,
                        Attempt("uni:white_wild4", true, "red")));
    // legacy no_bluffing.cpp:10 returns early for out-of-turn attempts, so an
    // otherwise-bluffing +4 is not flagged when it is a jump-in response.
    CHECK_FALSE(matcher(condition,
                        Attempt("uni:white_wild4", false, "red", "",
                                {"uni:red_5"})));
}

// --- fail-safe -------------------------------------------------------------

TEST_CASE("play_conditions: fail-safe when unbound or unresolved") {
    const PlayCardLookup lookup = Lookup();
    const PlayAttempt attempt =
        Attempt("uni:red_5", true, "red", "uni:red_7",
                {"uni:red_5"});
    // INFO: no PlayAttempt bound -> every play predicate is false.
    for (const auto& signature : ConditionCatalog()) {
        if (!signature.play_context) continue;
        CHECK_FALSE(EvaluatePlayCondition(Cond(signature.keyword), nullptr,
                                          lookup));
    }
    // Unknown kind -> facts predicates false.
    const PlayAttempt ghost =
        Attempt("uni:ghost", true, "red", "uni:red_7",
                {"uni:red_5"});
    CHECK_FALSE(EvaluatePlayCondition(Cond("plays_value", {{"value", "5"}}),
                                      &ghost, lookup));
    // INFO: an unknown kind carries no wild tag and matches nothing, so the
    //       composed deny now rejects it instead of letting it through.
    CHECK(EvaluatePlayCondition(MismatchCondition(), &ghost, lookup));
    // Empty lookup -> facts predicates false; turn and ownership still work.
    const PlayCardLookup none;
    CHECK(EvaluatePlayCondition(Cond("in_turn"), &attempt, none));
    CHECK(EvaluatePlayCondition(Cond("owns_card"), &attempt, none));
    CHECK_FALSE(EvaluatePlayCondition(Cond("plays_value", {{"value", "5"}}),
                                      &attempt, none));
    CHECK_FALSE(EvaluatePlayCondition(Cond("plays_matches_top"), &attempt,
                                      none));
    // Malformed conditions and unknown keywords -> false.
    CHECK_FALSE(EvaluatePlayCondition(json(5), &attempt, lookup));
    CHECK_FALSE(EvaluatePlayCondition(json::object(), &attempt, lookup));
    CHECK_FALSE(EvaluatePlayCondition(
        json{{"plays_value", {{"value", "5"}}}, {"other", 1}}, &attempt,
        lookup));
    CHECK_FALSE(EvaluatePlayCondition(Cond("not_a_keyword"), &attempt, lookup));
    // INFO: a group needs a non-empty array of conditions.
    CHECK_FALSE(
        EvaluatePlayCondition(Cond("all_of", json::array()), &attempt, lookup));
    CHECK_FALSE(EvaluatePlayCondition(Cond("all_of", "nope"), &attempt, lookup));
}

// --- pipeline integration --------------------------------------------------

TEST_CASE("play_conditions: matcher drives the restriction pipeline") {
    PlayConditionMatcher matcher(Lookup());
    const std::vector<RestrictionEntry> entries = {
        {"uni:turn_order", "deny", Cond("plays_out_of_turn")},
        {"uni:match_type_or_value", "deny", MismatchCondition()},
        {"uni:must_own_card", "deny", Cond("plays_unowned")},
    };
    // Legal in-turn play of an owned, colour-matching card.
    CHECK(EvaluatePlayRestrictions(
              entries,
              Attempt("uni:red_5", true, "red", "uni:green_7",
                      {"uni:red_5"}),
              matcher)
              .allowed);
    // Out-of-turn play is denied by turn_order.
    const auto out = EvaluatePlayRestrictions(
        entries,
        Attempt("uni:red_5", false, "red", "uni:green_7",
                {"uni:red_5"}),
        matcher);
    CHECK_FALSE(out.allowed);
    CHECK(out.reason_id == "uni:turn_order");
    // A card matching neither colour nor value is denied by type_or_value.
    const auto mismatch = EvaluatePlayRestrictions(
        entries,
        Attempt("uni:blue_5", true, "red", "uni:green_7",
                {"uni:blue_5"}),
        matcher);
    CHECK_FALSE(mismatch.allowed);
    CHECK(mismatch.reason_id == "uni:match_type_or_value");
    // A card the player does not hold is denied by must_own_card.
    const auto foreign = EvaluatePlayRestrictions(
        entries,
        Attempt("uni:red_5", true, "red", "uni:green_7",
                {"uni:blue_5"}),
        matcher);
    CHECK_FALSE(foreign.allowed);
    CHECK(foreign.reason_id == "uni:must_own_card");
    // jump_in: deny out-of-turn, allow identical-to-top (rescues).
    const std::vector<RestrictionEntry> jump_in = {
        {"uni:turn_order", "deny", Cond("plays_out_of_turn")},
        {"jump_in:allow_identical", "allow",
         Cond("plays_identical_out_of_turn")},
    };
    CHECK(EvaluatePlayRestrictions(
              jump_in,
              Attempt("uni:red_7", false, "", "uni:red_7",
                      {"uni:red_7"}),
              matcher)
              .allowed);
    // no_bluffing: deny a bluffing +4.
    const std::vector<RestrictionEntry> no_bluff = {
        {"no_bluffing:no_bluff", "deny", NoBluffingCondition()},
    };
    const auto bluff = EvaluatePlayRestrictions(
        no_bluff,
        Attempt("uni:white_wild4", true, "red", "", {"uni:red_5"}),
        matcher);
    CHECK_FALSE(bluff.allowed);
    CHECK(bluff.reason_id == "no_bluffing:no_bluff");
    // jump_in + no_bluffing: an in-turn +4 on a +4 is not a jump-in, so the
    // jump-in allow must not rescue the bluff.
    std::vector<RestrictionEntry> both = no_bluff;
    both.insert(both.end(), jump_in.begin(), jump_in.end());
    const auto bluff_on_four = EvaluatePlayRestrictions(
        both,
        Attempt("uni:white_wild4", true, "red", "uni:white_wild4",
                {"uni:white_wild4", "uni:red_5"}),
        matcher);
    CHECK_FALSE(bluff_on_four.allowed);
    CHECK(bluff_on_four.reason_id == "no_bluffing:no_bluff");
}

// --- validator accept / reject ---------------------------------------------

TEST_CASE("validator: accepts every new play-context keyword") {
    const std::vector<json> accepted = {
        Cond("in_turn"),
        Cond("plays_out_of_turn"),
        Cond("plays_matches_active"),
        Cond("plays_matches_top"),
        Cond("plays_identical_to_top"),
        Cond("plays_identical_out_of_turn"),
        Cond("plays_kind", {{"kind", "alpha:c1"}}),
        Cond("plays_tag", {{"tag", "stackable"}}),
        Cond("plays_color", {{"color", "red"}}),
        Cond("plays_value", {{"value", "5"}}),
        Cond("owns_card"),
        Cond("plays_unowned"),
        Cond("holds_active_color"),
        Cond("plays_stack_response", {{"tag", "stackable"}}),
        json{{"all_of", json::array({Cond("in_turn"), Cond("owns_card")})}},
    };
    SemanticValidator validator(SchemaDir());
    for (const json& condition : accepted) {
        const auto errors = validator.ValidateMod(PlayMod(condition));
        CHECK_MESSAGE(errors.empty(), condition.dump());
    }
}

TEST_CASE("validator: rejects malformed play-context conditions") {
    SemanticValidator validator(SchemaDir());
    // Unknown keyword.
    CHECK(HasCheck(validator.ValidateMod(PlayMod(Cond("plays_mystery"))),
                   "op.unknown"));
    // No-arg predicate with arguments.
    CHECK(HasCheck(
        validator.ValidateMod(
            PlayMod(json{{"plays_matches_active", {{"bogus", 1}}}})),
        "op.arity"));
    // Required arg missing.
    CHECK(HasCheck(
        validator.ValidateMod(PlayMod(json{{"plays_value", json::object()}})),
        "op.arity"));
    // Wrong arg type.
    CHECK(HasCheck(
        validator.ValidateMod(PlayMod(json{{"plays_value", {{"value", 5}}}})),
        "op.type"));
    // Unknown extra arg.
    CHECK(HasCheck(
        validator.ValidateMod(PlayMod(
            json{{"plays_value", {{"value", "5"}, {"extra", 1}}}})),
        "op.arity"));
    // A group needs a non-empty array of conditions.
    CHECK(HasCheck(
        validator.ValidateMod(PlayMod(json{{"all_of", json::array()}})),
        "op.arity"));
    // A group child must be a known condition.
    CHECK(HasCheck(
        validator.ValidateMod(PlayMod(json{
            {"all_of", json::array({Cond("plays_mystery")})}})),
        "op.unknown"));
}
