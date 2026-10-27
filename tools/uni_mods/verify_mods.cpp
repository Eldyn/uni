#include "uni_mods/verify_mods.hpp"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <match/cardschema/internal.hpp>
#include <match/expr/diagnostic.hpp>
#include <match/expr/verify_command.hpp>
#include <match/modload/artifacts.hpp>

#include "uni_mods/content.hpp"

namespace uni_mods {

namespace {

constexpr std::string_view kUsage =
    "usage: uni-mods verify --mods-root <dir> [--mod <id>] [--deck <identifier>]\n";

constexpr std::string_view kMoreDiagnosticsMarker = "more diagnostics not shown";
constexpr std::size_t kMaximumMods = 64;

struct Options {
    std::string mods_root;
    std::string mod;
    std::string deck;
    bool has_mods_root = false;
    bool has_mod = false;
    bool has_deck = false;
};

// INFO: one row per flag drives both the "given twice" check and the value read,
// so a new flag costs no branch.
struct FlagBinding {
    std::string_view name;
    std::string Options::* value;
    bool Options::* seen;
};

constexpr FlagBinding kFlagBindings[] = {
    {"--mods-root", &Options::mods_root, &Options::has_mods_root},
    {"--mod", &Options::mod, &Options::has_mod},
    {"--deck", &Options::deck, &Options::has_deck},
};

// INFO: `complete` is set when every required flag is present. `usage_only`
// marks the missing-flag case, whose only output is the usage line.
struct ParseResult {
    bool complete = false;
    bool usage_only = false;
    std::string error;
};

ParseResult ParseArgs(const std::vector<std::string>& args, Options& options) {
    for (std::size_t index = 1; index < args.size(); ++index) {
        const std::string& arg = args[index];
        const FlagBinding* binding = nullptr;
        for (const FlagBinding& candidate : kFlagBindings) {
            if (arg == candidate.name) {
                binding = &candidate;
                break;
            }
        }
        if (binding == nullptr) {
            return {false, false, "unknown flag \"" + arg + "\""};
        }
        if (options.*(binding->seen)) {
            return {false, false, "flag \"" + std::string(binding->name) + "\" given twice"};
        }
        if (index + 1 >= args.size()) {
            return {false, false, std::string(binding->name) + " needs a value"};
        }
        options.*(binding->value) = args[++index];
        options.*(binding->seen) = true;
    }
    if (!options.has_mods_root) {
        return {false, true, {}};
    }
    return {true, false, {}};
}

// INFO: a diagnostic is reported when it belongs to no mod folder (a
// root-level or set-level problem), when it belongs to the selected mod, or
// when the selected mod is named in the message (a cross-mod conflict).
bool IsReported(const match::expr::Diagnostic& diagnostic,
                const std::optional<std::string>& selected_mod,
                const std::vector<match::modload::ModReport>& reports) {
    if (!selected_mod.has_value()) {
        return true;
    }
    // INFO: the card-schema loader labels its files `mods/<id>/...`, while the
    //       mod loader reports the real folder path; accept both shapes.
    std::string owner_id;
    constexpr std::string_view kModsPrefix = "mods/";
    if (diagnostic.file.compare(0, kModsPrefix.size(), kModsPrefix) == 0) {
        const std::size_t slash = diagnostic.file.find('/', kModsPrefix.size());
        owner_id = diagnostic.file.substr(kModsPrefix.size(),
                                          slash == std::string::npos
                                              ? std::string::npos
                                              : slash - kModsPrefix.size());
    } else if (const match::modload::ModReport* owner =
                   OwnerOf(diagnostic.file, reports);
               owner != nullptr) {
        owner_id = owner->mod_id;
    }
    if (owner_id.empty()) {
        return true;
    }
    if (owner_id == *selected_mod) {
        return true;
    }
    const std::string namespace_token = *selected_mod + ":";
    return diagnostic.message.find(namespace_token) != std::string::npos
           || diagnostic.suggestion.find(namespace_token) != std::string::npos;
}

std::vector<match::expr::Diagnostic> FilterDiagnostics(
    std::vector<match::expr::Diagnostic> diagnostics,
    const std::optional<std::string>& selected_mod,
    const std::vector<match::modload::ModReport>& reports) {
    std::vector<match::expr::Diagnostic> reported;
    reported.reserve(diagnostics.size());
    for (match::expr::Diagnostic& diagnostic : diagnostics) {
        if (IsReported(diagnostic, selected_mod, reports)) {
            reported.push_back(std::move(diagnostic));
        }
    }
    return reported;
}

// INFO: prints at most the shared diagnostic cap, then one marker line when the
// report is longer, so a hopeless folder cannot flood the terminal.
void PrintReport(const std::vector<match::expr::Diagnostic>& reported,
                 std::ostream& err) {
    const std::size_t shown =
        std::min(reported.size(), match::cardschema::internal::kMaximumDiagnostics);
    for (std::size_t index = 0; index < shown; ++index) {
        err << match::expr::FormatDiagnostic(reported[index]) << "\n";
    }
    if (reported.size() > shown) {
        err << kMoreDiagnosticsMarker << "\n";
    }
}

void PrintWarnings(const std::vector<match::expr::Diagnostic>& warnings,
                   const std::optional<std::string>& selected_mod,
                   const std::vector<match::modload::ModReport>& reports,
                   std::ostream& err) {
    const std::vector<match::expr::Diagnostic> reported =
        FilterDiagnostics(warnings, selected_mod, reports);
    const std::size_t shown =
        std::min(reported.size(),
                 match::cardschema::internal::kMaximumDiagnostics);
    for (std::size_t index = 0; index < shown; ++index) {
        err << "warning: " << match::expr::FormatDiagnostic(reported[index])
            << "\n";
    }
    if (reported.size() > shown) {
        err << "more warnings not shown\n";
    }
}

std::size_t DeckTotal(const match::modload::DeckDef& deck) {
    std::size_t total = 0;
    for (const auto& [kind, count] : deck.cards) {
        (void)kind;
        if (count > 0) {
            total += static_cast<std::size_t>(count);
        }
    }
    return total;
}

int UnknownModError(const std::string& root, const std::string& selected,
                    const std::vector<match::modload::ModReport>& reports,
                    std::ostream& err) {
    std::vector<std::string> mod_ids;
    mod_ids.reserve(reports.size());
    for (const match::modload::ModReport& report : reports) {
        mod_ids.push_back(report.mod_id);
    }
    match::expr::Diagnostic diagnostic;
    diagnostic.file = root;
    diagnostic.pointer = std::string(match::expr::kRootPointer);
    diagnostic.message = "unknown mod \"" + selected + "\"";
    diagnostic.suggestion = match::expr::SuggestClosest(selected, mod_ids);
    err << match::expr::FormatDiagnostic(diagnostic) << "\n";
    return 1;
}

int UnknownDeckError(const std::string& root, const std::string& selected,
                     const std::vector<std::string>& deck_ids,
                     std::ostream& err) {
    match::expr::Diagnostic diagnostic;
    diagnostic.file = root;
    diagnostic.pointer = std::string(match::expr::kRootPointer);
    diagnostic.message = "unknown deck \"" + selected + "\"";
    diagnostic.suggestion = match::expr::SuggestClosest(selected, deck_ids);
    err << match::expr::FormatDiagnostic(diagnostic) << "\n";
    return 1;
}

int RunVerifyModsImpl(const std::vector<std::string>& args, std::ostream& out,
                      std::ostream& err) {
    if (args.empty()) {
        err << kUsage;
        return 2;
    }
    if (args[0] != "verify") {
        err << "unknown command \"" << args[0] << "\"\n" << kUsage;
        return 2;
    }
    Options options;
    const ParseResult parsed = ParseArgs(args, options);
    if (!parsed.complete) {
        if (!parsed.usage_only) {
            err << parsed.error << "\n";
        }
        err << kUsage;
        return 2;
    }

    LoadedContent content;
    if (!LoadContent(options.mods_root, content, err)) {
        return 3;
    }

    const std::optional<std::string> selected_mod =
        options.has_mod ? std::optional<std::string>(options.mod) : std::nullopt;
    const std::vector<match::modload::ModReport>& reports = content.result.reports;

    if (reports.size() > kMaximumMods) {
        match::expr::Diagnostic diagnostic;
        diagnostic.file = options.mods_root;
        diagnostic.pointer = std::string(match::expr::kRootPointer);
        diagnostic.message = "too many mods (more than "
                             + std::to_string(kMaximumMods) + ")";
        err << match::expr::FormatDiagnostic(diagnostic) << "\n";
        return 1;
    }

    if (reports.empty()) {
        if (content.errors.empty()) {
            err << "no mods found in \"" << options.mods_root << "\"\n";
            return 1;
        }
        PrintReport(FilterDiagnostics(std::move(content.errors), selected_mod,
                                     reports),
                    err);
        return 1;
    }

    if (selected_mod.has_value()) {
        const bool found =
            std::any_of(reports.begin(), reports.end(),
                        [&](const match::modload::ModReport& report) {
                            return report.mod_id == *selected_mod;
                        });
        if (!found) {
            return UnknownModError(options.mods_root, *selected_mod, reports, err);
        }
    }

    std::vector<std::string> deck_ids;
    for (const match::modload::LoadedMod& mod : content.result.mods) {
        if (selected_mod.has_value() && mod.manifest.id != *selected_mod) {
            continue;
        }
        for (const match::modload::DeckDef& deck : mod.decks) {
            deck_ids.push_back(deck.deck_id);
        }
    }
    if (options.has_deck
        && std::find(deck_ids.begin(), deck_ids.end(), options.deck)
               == deck_ids.end()
        && content.errors.empty()) {
        return UnknownDeckError(options.mods_root, options.deck, deck_ids, err);
    }

    PrintWarnings(content.warnings, selected_mod, reports, err);

    const std::vector<match::expr::Diagnostic> reported =
        FilterDiagnostics(std::move(content.errors), selected_mod, reports);
    if (!reported.empty()) {
        PrintReport(reported, err);
        return 1;
    }

    out << "ok\n";
    for (const match::modload::LoadedMod& mod : content.result.mods) {
        if (selected_mod.has_value() && mod.manifest.id != *selected_mod) {
            continue;
        }
        for (const match::modload::DeckDef& deck : mod.decks) {
            if (options.has_deck && deck.deck_id != options.deck) {
                continue;
            }
            out << "deck " << deck.deck_id << ": " << DeckTotal(deck)
                << " cards\n";
        }
    }
    return 0;
}

}  // namespace

int RunVerifyMods(const std::vector<std::string>& args, std::ostream& out,
                  std::ostream& err) {
    try {
        return RunVerifyModsImpl(args, out, err);
    } catch (const std::exception& error) {
        err << "internal error: " << error.what() << "\n";
        return 3;
    }
}

int RunVerifyCommand(const std::vector<std::string>& args, std::ostream& out,
                     std::ostream& err) {
    bool has_mods_root = false;
    bool has_schema = false;
    // INFO: only the flag positions matter; a value that looks like a flag (the
    // `--expression` text of the phase-1 command) must not select a verifier.
    for (std::size_t index = 1; index < args.size(); index += 2) {
        const std::string& arg = args[index];
        if (arg == "--mods-root") {
            has_mods_root = true;
        } else if (arg == "--schema") {
            has_schema = true;
        }
    }
    if (has_mods_root && has_schema) {
        err << "--mods-root cannot be combined with --schema\n" << kUsage;
        return 2;
    }
    if (has_mods_root) {
        return RunVerifyMods(args, out, err);
    }
    return match::expr::RunVerify(args, out, err);
}

}  // namespace uni_mods
