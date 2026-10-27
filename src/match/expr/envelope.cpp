#include <match/expr/envelope.hpp>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <string>
#include <utility>

#include <match/expr/diagnostic.hpp>

namespace match::expr::envelope {

namespace {

std::string PointerFor(std::string_view key) {
    return AppendPointerToken(kRootPointer, key);
}

void AddEnvelopeError(std::vector<Diagnostic>& diagnostics,
                      const std::string& file, const char* code,
                      const std::string& pointer, std::string message,
                      std::string suggestion = {}) {
    Diagnostic diagnostic;
    diagnostic.file = file;
    diagnostic.pointer = pointer;
    diagnostic.message = std::move(message);
    diagnostic.suggestion = std::move(suggestion);
    diagnostic.code = code;
    diagnostics.push_back(std::move(diagnostic));
}

const std::vector<std::string_view>& SuggestionCandidates(
    const std::vector<std::string_view>* allowed_roots) {
    if (allowed_roots != nullptr && !allowed_roots->empty()) {
        return *allowed_roots;
    }
    static const std::vector<std::string_view> every(std::begin(kRootKeys),
                                                     std::end(kRootKeys));
    return every;
}

}  // namespace

bool IsRootKey(std::string_view key) {
    return std::find(std::begin(kRootKeys), std::end(kRootKeys), key)
           != std::end(kRootKeys);
}

bool IsSupportedFormatVersion(std::string_view text) {
    if (text.empty()) return false;
    std::size_t start = 0;
    int parts = 0;
    int major = -1;
    while (start <= text.size()) {
        const std::size_t dot = text.find('.', start);
        const std::size_t end = dot == std::string_view::npos ? text.size() : dot;
        if (end == start) return false;
        int value = 0;
        const auto parsed =
            std::from_chars(text.data() + start, text.data() + end, value);
        if (parsed.ec != std::errc() || parsed.ptr != text.data() + end) {
            return false;
        }
        if (parts == 0) major = value;
        ++parts;
        if (dot == std::string_view::npos) break;
        start = dot + 1;
    }
    return parts <= 3 && major == kSupportedMajor;
}

ReadResult ReadEnvelope(const nlohmann::json& document, const Spec& spec,
                        const std::string& file,
                        std::vector<Diagnostic>& diagnostics) {
    ReadResult result;
    if (!document.is_object()) return result;

    bool version_ok = false;
    const auto version = document.find(std::string(kFormatVersionKey));
    if (version == document.end()) {
        AddEnvelopeError(diagnostics, file, "envelope.format_version",
                         PointerFor(kFormatVersionKey),
                         "v1 file needs 'format_version' with major version 1");
    } else if (!version->is_string()
               || !IsSupportedFormatVersion(version->get<std::string>())) {
        AddEnvelopeError(diagnostics, file, "envelope.format_version",
                         PointerFor(kFormatVersionKey),
                         "'format_version' must be a version string with major "
                         "version 1");
    } else {
        version_ok = true;
    }

    std::vector<std::string> roots;
    for (auto it = document.begin(); it != document.end(); ++it) {
        if (it.key() != kFormatVersionKey) roots.push_back(it.key());
    }

    bool root_ok = false;
    std::string root;
    if (roots.empty()) {
        AddEnvelopeError(diagnostics, file, "envelope.root.missing",
                         std::string(kRootPointer),
                         "v1 file needs exactly one root key");
    } else if (roots.size() > 1) {
        std::string names;
        for (std::size_t index = 0; index < roots.size(); ++index) {
            if (index != 0) names += ", ";
            names += "'" + roots[index] + "'";
        }
        AddEnvelopeError(diagnostics, file, "envelope.root.multiple",
                         std::string(kRootPointer),
                         "v1 file needs exactly one root key; found " + names);
    } else {
        root = roots.front();
        const bool known = IsRootKey(root);
        const bool allowed = !spec.expected_root.empty()
                                 ? root == spec.expected_root
                             : spec.allowed_roots == nullptr
                                 || std::find(spec.allowed_roots->begin(),
                                              spec.allowed_roots->end(),
                                              root)
                                        != spec.allowed_roots->end();
        if (!known) {
            const std::vector<std::string_view>& candidates =
                SuggestionCandidates(spec.allowed_roots);
            AddEnvelopeError(diagnostics, file, "envelope.root.unknown",
                             PointerFor(root), "unknown v1 root key '" + root + "'",
                             SuggestClosest(root, std::vector<std::string>(
                                                      candidates.begin(),
                                                      candidates.end())));
        } else if (!allowed && spec.expected_root.empty()) {
            AddEnvelopeError(diagnostics, file, "envelope.root.folder",
                             PointerFor(root),
                             "root key '" + root + "' is not allowed in "
                                 + std::string(spec.folder) + "/");
        } else if (!allowed) {
            AddEnvelopeError(diagnostics, file, "envelope.type",
                             PointerFor(root),
                             "expected root key '" + std::string(spec.expected_root)
                                 + "' but the file declares '" + root + "'");
        } else {
            const auto found = document.find(root);
            if (found == document.end() || !found->is_object()) {
                AddEnvelopeError(diagnostics, file, "envelope.type",
                                 PointerFor(root),
                                 "root key '" + root + "' must hold an object");
            } else {
                root_ok = true;
                result.body = *found;
            }
        }
    }

    result.ok = version_ok && root_ok;
    if (result.ok) result.root = std::move(root);
    return result;
}

}  // namespace match::expr::envelope
