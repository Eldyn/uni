#include "uni_mods/explain.hpp"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <match/cardschema/internal.hpp>
#include <match/cardschema/model.hpp>
#include <match/expr/diagnostic.hpp>
#include <match/modload/artifacts.hpp>

#include "uni_mods/content.hpp"

namespace uni_mods {

namespace {

constexpr std::string_view kUsage =
    "usage: uni-mods explain <mod|deck|kind|rule> <identifier> "
    "[--mods-root <dir>]\n";
constexpr std::string_view kDefaultModsRoot = "mods";

struct ExplainOptions {
    std::string type;
    std::string identifier;
    std::string mods_root = std::string(kDefaultModsRoot);
    bool has_mods_root = false;
};

struct ParseResult {
    bool complete = false;
    std::string error;
};

ParseResult ParseArgs(const std::vector<std::string>& args,
                      ExplainOptions& options) {
    std::vector<std::string> positional;
    for (std::size_t index = 1; index < args.size(); ++index) {
        const std::string& arg = args[index];
        if (arg == "--mods-root") {
            if (options.has_mods_root) {
                return {false, "flag \"--mods-root\" given twice"};
            }
            if (index + 1 >= args.size()) {
                return {false, "--mods-root needs a value"};
            }
            options.mods_root = args[++index];
            options.has_mods_root = true;
            continue;
        }
        if (arg.rfind("--", 0) == 0) {
            return {false, "unknown flag \"" + arg + "\""};
        }
        positional.push_back(arg);
    }
    if (positional.size() != 2) {
        return {false, {}};
    }
    options.type = positional[0];
    options.identifier = positional[1];
    return {true, {}};
}

std::string Join(const std::vector<std::string>& values) {
    std::string result;
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (index != 0) result += ", ";
        result += values[index];
    }
    return result;
}

void PrintWarnings(const LoadedContent& content, std::ostream& err) {
    for (const match::expr::Diagnostic& warning : content.warnings) {
        err << "warning: " << match::expr::FormatDiagnostic(warning) << "\n";
    }
}

void PrintBlocking(const LoadedContent& content, std::ostream& err) {
    const std::size_t shown =
        std::min(content.errors.size(),
                 match::cardschema::internal::kMaximumDiagnostics);
    for (std::size_t index = 0; index < shown; ++index) {
        err << match::expr::FormatDiagnostic(content.errors[index]) << "\n";
    }
    if (content.errors.size() > shown) {
        err << "more diagnostics not shown\n";
    }
}

int UnknownArtifact(const std::string& root, const std::string& type,
                    const std::string& identifier,
                    const std::vector<std::string>& candidates,
                    std::ostream& err) {
    match::expr::Diagnostic diagnostic;
    diagnostic.file = root;
    diagnostic.pointer = std::string(match::expr::kRootPointer);
    diagnostic.message = "unknown " + type + " \"" + identifier + "\"";
    diagnostic.suggestion = match::expr::SuggestClosest(identifier, candidates);
    err << match::expr::FormatDiagnostic(diagnostic) << "\n";
    return 1;
}

const match::modload::LoadedMod* FindMod(
    const match::modload::LoadResult& result, const std::string& id) {
    for (const match::modload::LoadedMod& mod : result.mods) {
        if (mod.manifest.id == id) return &mod;
    }
    return nullptr;
}

const match::modload::LoadedMod* FindDeckOwner(
    const match::modload::LoadResult& result, const std::string& id,
    const match::modload::DeckDef** deck) {
    for (const match::modload::LoadedMod& mod : result.mods) {
        for (const match::modload::DeckDef& candidate : mod.decks) {
            if (candidate.deck_id != id) continue;
            *deck = &candidate;
            return &mod;
        }
    }
    return nullptr;
}

void PrintMod(const match::modload::LoadedMod& mod, std::ostream& out) {
    out << "mod " << mod.manifest.id << "\n";
    out << "  name: " << mod.manifest.name << "\n";
    out << "  version: " << mod.manifest.version << "\n";
    if (!mod.manifest.author.empty()) {
        out << "  author: " << mod.manifest.author << "\n";
    }
    if (!mod.manifest.description.empty()) {
        out << "  description: " << mod.manifest.description << "\n";
    }
    out << "  folder: " << mod.path << "\n";
    std::vector<std::string> requirements;
    for (const match::modload::ModRequirement& requirement :
         mod.manifest.requirements) {
        requirements.push_back(requirement.mod
                               + (requirement.version.empty()
                                      ? std::string()
                                      : " " + requirement.version));
    }
    if (!requirements.empty()) {
        out << "  requires: " << Join(requirements) << "\n";
    }
    if (!mod.manifest.tag_uses.empty()) {
        out << "  tags: " << Join(mod.manifest.tag_uses) << "\n";
    }
    for (const match::modload::ModModification& modification :
         mod.manifest.modifies) {
        out << "  modifies " << modification.kind << ": "
            << modification.selector << "\n";
    }
    for (const match::modload::SettingDecl& setting : mod.manifest.settings) {
        out << "  setting " << setting.id << ": " << setting.type;
        if (!setting.default_value.is_null()) {
            out << " = " << setting.default_value.dump();
        }
        out << "\n";
    }
    /* INFO: one line per artifact set that is non-empty, so the summary names
     *       every count the loader knows instead of six of them, without
     *       printing a wall of zeroes for the folders a mod does not ship. */
    const auto count = [&out](const char* label, std::size_t value) {
        if (value != 0) out << "  " << label << ": " << value << "\n";
    };
    count("rules", mod.rules.size());
    count("statuses", mod.statuses.size());
    count("mutations", mod.mutations.size());
    count("kinds", mod.card_schema.kinds.size());
    count("cards", mod.cards.size());
    count("attributes", mod.card_schema.attributes.size());
    count("properties", mod.card_schema.properties.size());
    count("presentations", mod.presentations.size());
    count("bindings", mod.bindings.size());
    count("tables", mod.tables.size());
    count("entities", mod.entities.size());
    count("events", mod.events.size());
    count("streaks", mod.streaks.size());
    count("derived", mod.derived_events.size());
    count("glossary", mod.glossary.size());
    count("texts", mod.texts.size());
    std::vector<std::string> decks;
    for (const match::modload::DeckDef& deck : mod.decks) {
        decks.push_back(deck.deck_id);
    }
    if (!decks.empty()) {
        out << "  decks: " << Join(decks) << "\n";
    }
}

void PrintDeck(const match::modload::LoadedMod& owner,
               const match::modload::DeckDef& deck, std::ostream& out) {
    std::size_t total = 0;
    for (const auto& [kind, count] : deck.cards) {
        (void)kind;
        if (count > 0) total += static_cast<std::size_t>(count);
    }
    out << "deck " << deck.deck_id << " (" << total << " cards)\n";
    out << "  mod: " << owner.manifest.id << "\n";
    out << "  name: " << deck.name << "\n";
    if (!deck.mods.empty()) {
        out << "  mods: " << Join(deck.mods) << "\n";
    }
    for (const auto& [kind, count] : deck.cards) {
        out << "  " << kind << " x " << count << "\n";
    }
}

void PrintKind(const match::modload::LoadResult& result,
               const match::modload::LoadedMod& mod,
               const match::cardschema::KindTemplate& kind, std::ostream& out) {
    out << "kind " << kind.identifier << "\n";
    out << "  mod: " << mod.manifest.id << "\n";
    out << "  file: " << kind.file << "\n";
    out << "  abstract: " << (kind.is_abstract ? "yes" : "no") << "\n";
    if (!kind.extends.empty()) {
        out << "  extends: " << kind.extends << "\n";
    }
    if (!kind.tags.empty()) {
        out << "  tags: " << Join(kind.tags) << "\n";
    }
    if (!kind.slots.empty()) {
        out << "  slots:";
        for (const match::cardschema::SlotBinding& slot : kind.slots) {
            out << " " << slot.name << "=" << slot.attribute;
        }
        out << "\n";
    }
    if (!kind.identifier_format.empty()) {
        out << "  identifier_format: " << kind.identifier_format << "\n";
    }
    if (!kind.title_format.empty()) {
        out << "  title_format: " << kind.title_format << "\n";
    }
    if (!kind.contribute.empty()) {
        out << "  contribute:";
        for (const auto& [slot, contribution] : kind.contribute) {
            (void)contribution;
            out << " " << slot;
        }
        out << "\n";
    }
    std::size_t cards = 0;
    for (const match::modload::CardDef& card : mod.cards) {
        if (card.template_id == kind.identifier) ++cards;
    }
    out << "  cards: " << cards << "\n";
    std::vector<std::string> rules;
    for (const match::modload::LoadedMod& candidate : result.mods) {
        for (const match::modload::RuleDef& rule : candidate.rules) {
            if (rule.raw.dump().find(kind.identifier) != std::string::npos) {
                rules.push_back(rule.rule_id);
            }
        }
    }
    if (!rules.empty()) {
        out << "  rules: " << Join(rules) << "\n";
    }
}

void PrintRule(const match::modload::LoadedMod& mod,
               const match::modload::RuleDef& rule, std::ostream& out) {
    out << "rule " << rule.rule_id << "\n";
    out << "  mod: " << mod.manifest.id << "\n";
    out << "  file: " << rule.path << "\n";
    const nlohmann::json& body =
        rule.raw.contains("rule") && rule.raw["rule"].is_object() ? rule.raw["rule"]
                                                                  : rule.raw;
    if (body.is_object()) {
        if (body.contains("event") && body["event"].is_string()) {
            out << "  event: " << body["event"].get<std::string>() << "\n";
        }
        if (body.contains("when") && body["when"].is_string()) {
            out << "  when: " << body["when"].get<std::string>() << "\n";
        }
        if (body.contains("steps") && body["steps"].is_array()) {
            out << "  steps: " << body["steps"].size() << "\n";
        }
    }
    if (!rule.tags.empty()) {
        out << "  tags: " << Join(rule.tags) << "\n";
    }
    out << "  body:\n";
    std::istringstream printed(rule.raw.dump(2));
    std::string line;
    while (std::getline(printed, line)) {
        out << "    " << line << "\n";
    }
}

int RunExplainImpl(const std::vector<std::string>& args, std::ostream& out,
                   std::ostream& err) {
    if (args.empty() || args[0] != "explain") {
        err << kUsage;
        return 2;
    }
    ExplainOptions options;
    const ParseResult parsed = ParseArgs(args, options);
    if (!parsed.complete) {
        if (!parsed.error.empty()) {
            err << parsed.error << "\n";
        }
        err << kUsage;
        return 2;
    }

    LoadedContent content;
    if (!LoadContent(options.mods_root, content, err)) {
        return 3;
    }
    PrintWarnings(content, err);
    if (!content.errors.empty()) {
        PrintBlocking(content, err);
        return 1;
    }

    const match::modload::LoadResult& result = content.result;
    if (options.type == "mod") {
        const match::modload::LoadedMod* mod =
            FindMod(result, options.identifier);
        if (mod == nullptr) {
            std::vector<std::string> candidates;
            for (const match::modload::LoadedMod& candidate : result.mods) {
                candidates.push_back(candidate.manifest.id);
            }
            return UnknownArtifact(options.mods_root, "mod",
                                   options.identifier, candidates, err);
        }
        PrintMod(*mod, out);
        return 0;
    }
    if (options.type == "deck") {
        const match::modload::DeckDef* deck = nullptr;
        const match::modload::LoadedMod* owner =
            FindDeckOwner(result, options.identifier, &deck);
        if (owner == nullptr) {
            std::vector<std::string> candidates;
            for (const match::modload::LoadedMod& mod : result.mods) {
                for (const match::modload::DeckDef& candidate : mod.decks) {
                    candidates.push_back(candidate.deck_id);
                }
            }
            return UnknownArtifact(options.mods_root, "deck",
                                   options.identifier, candidates, err);
        }
        PrintDeck(*owner, *deck, out);
        return 0;
    }
    if (options.type == "kind") {
        for (const match::modload::LoadedMod& mod : result.mods) {
            for (const match::cardschema::KindTemplate& kind :
                 mod.card_schema.kinds) {
                if (kind.identifier != options.identifier) continue;
                PrintKind(result, mod, kind, out);
                return 0;
            }
        }
        std::vector<std::string> candidates;
        for (const match::modload::LoadedMod& mod : result.mods) {
            for (const match::cardschema::KindTemplate& kind :
                 mod.card_schema.kinds) {
                candidates.push_back(kind.identifier);
            }
        }
        return UnknownArtifact(options.mods_root, "kind", options.identifier,
                               candidates, err);
    }
    if (options.type == "rule") {
        for (const match::modload::LoadedMod& mod : result.mods) {
            for (const match::modload::RuleDef& rule : mod.rules) {
                if (rule.rule_id != options.identifier) continue;
                PrintRule(mod, rule, out);
                return 0;
            }
        }
        std::vector<std::string> candidates;
        for (const match::modload::LoadedMod& mod : result.mods) {
            for (const match::modload::RuleDef& rule : mod.rules) {
                candidates.push_back(rule.rule_id);
            }
        }
        return UnknownArtifact(options.mods_root, "rule", options.identifier,
                               candidates, err);
    }

    err << "unknown explain type \"" << options.type
        << "\" (expected mod, deck, kind or rule)\n"
        << kUsage;
    return 2;
}

}  // namespace

int RunExplain(const std::vector<std::string>& args, std::ostream& out,
               std::ostream& err) {
    try {
        return RunExplainImpl(args, out, err);
    } catch (const std::exception& error) {
        err << "internal error: " << error.what() << "\n";
        return 3;
    }
}

}  // namespace uni_mods
