#include "uni_mods/pack.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include <common/base64.hpp>
#include <workshop/bundle.hpp>

namespace uni_mods {
namespace {

namespace fs = std::filesystem;
using nlohmann::json;

int Fail(std::ostream& err, const std::string& message) {
    err << "error: " << message << "\n";
    return 1;
}

bool ReadFile(const fs::path& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    out = buffer.str();
    return true;
}

std::size_t SegmentCount(const std::string& path) {
    return static_cast<std::size_t>(
        std::count(path.begin(), path.end(), '/')) + 1;
}

}  // namespace

int RunPackCommand(const std::vector<std::string>& args, std::ostream& out,
                   std::ostream& err) {
    if (args.size() < 3) {
        err << "usage: uni_mods pack <folder> <out.json> --namespace <name>\n";
        return 2;
    }
    std::string namespace_id;
    for (std::size_t index = 3; index < args.size(); ++index) {
        if (args[index] == "--namespace" && index + 1 < args.size()) {
            namespace_id = args[++index];
            continue;
        }
        err << "unknown option \"" << args[index] << "\"\n"
            << "usage: uni_mods pack <folder> <out.json> --namespace <name>\n";
        return 2;
    }
    if (namespace_id.empty()) {
        err << "--namespace is required: it is the bundle id before the colon\n";
        return 2;
    }
    const fs::path folder = args[1];
    const fs::path target = args[2];

    std::error_code error;
    if (!fs::is_directory(folder, error)) {
        return Fail(err, "not a folder: " + folder.string());
    }
    if (!fs::is_regular_file(folder / "mod.json", error)) {
        return Fail(err, "mod.json is missing at the folder root");
    }

    std::string manifest_text;
    if (!ReadFile(folder / "mod.json", manifest_text)) {
        return Fail(err, "cannot read mod.json");
    }
    const json manifest = json::parse(manifest_text, nullptr, false);
    if (manifest.is_discarded() || !manifest.is_object()) {
        return Fail(err, "mod.json is not valid JSON");
    }
    const auto mod_it = manifest.find("mod");
    if (mod_it == manifest.end() || !mod_it->is_object()) {
        return Fail(err, "mod.json has no mod object");
    }
    // INFO: the manifest keeps its local id for the loader. The bundle id adds
    //       the publisher namespace so two authors cannot collide.
    const std::string local_id = mod_it->value("identifier", std::string());
    const std::string version = mod_it->value("version", std::string());
    const std::string mod_id = namespace_id + ":" + local_id;

    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        if (entry.is_symlink()) {
            return Fail(err, "symlinks are not allowed: " + entry.path().string());
        }
        if (!entry.is_regular_file()) continue;
        files.push_back(entry.path());
    }
    if (files.empty()) return Fail(err, "the folder has no files");
    if (files.size() > workshop::kMaxBundleFiles) {
        return Fail(err, "the folder has more files than a bundle allows");
    }
    std::sort(files.begin(), files.end());

    json encoded = json::object();
    std::size_t total = 0;
    for (const fs::path& path : files) {
        const std::string relative = fs::relative(path, folder, error).generic_string();
        if (error) return Fail(err, "cannot resolve " + path.string());
        if (relative.size() > workshop::kMaxBundlePathBytes ||
            SegmentCount(relative) > workshop::kMaxBundlePathSegments) {
            return Fail(err, "path is too long or too deep: " + relative);
        }
        const auto size = fs::file_size(path, error);
        if (error) return Fail(err, "cannot size " + relative);
        if (size > workshop::kMaxBundleFileBytes) {
            return Fail(err, "file is too large: " + relative);
        }
        total += size;
        if (total > workshop::kMaxBundleDecodedBytes) {
            return Fail(err, "the folder is larger than a bundle allows");
        }
        std::string bytes;
        if (!ReadFile(path, bytes)) return Fail(err, "cannot read " + relative);
        encoded[relative] = Base64::Encode(
            std::vector<std::uint8_t>(bytes.begin(), bytes.end()));
    }

    json document;
    document["format_version"] = "1.0.0";
    document["mod_id"] = mod_id;
    document["version"] = version;
    document["files"] = std::move(encoded);
    const std::string body = document.dump();

    const auto parsed = workshop::ParseBundle(body);
    if (!parsed) {
        return Fail(err, "the folder does not form a valid bundle: " +
                             parsed.error().message);
    }

    std::ofstream file(target, std::ios::binary | std::ios::trunc);
    if (!file) return Fail(err, "cannot write " + target.string());
    file.write(body.data(), static_cast<std::streamsize>(body.size()));
    file.close();
    if (!file) return Fail(err, "cannot finish " + target.string());

    out << "ok " << target.string() << " " << parsed->files.size()
        << " files " << total << " bytes\n";
    return 0;
}

}  // namespace uni_mods
