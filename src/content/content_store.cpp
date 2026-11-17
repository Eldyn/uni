#include "content/content_store.hpp"

#include "common/crypto_hash.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <ctime>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace uni::content {

namespace {

namespace fs = std::filesystem;
using nlohmann::json;

constexpr const char* kPngSignature = "\x89PNG\r\n\x1a\n";
constexpr std::size_t kPngSignatureSize = 8;

[[noreturn]] void Fail(const std::string& message) {
    throw std::runtime_error("content store: " + message);
}

std::string ReadWholeFile(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input.is_open()) Fail("cannot read '" + path.string() + "'");
    return std::string(std::istreambuf_iterator<char>(input),
                       std::istreambuf_iterator<char>());
}

/** @brief Write `bytes` to a sibling temp file, then rename over `path`. */
void WriteFileAtomic(const fs::path& path, const std::string& bytes) {
    fs::path temp = path;
    temp += ".tmp";
    {
        std::ofstream output(temp, std::ios::binary | std::ios::trunc);
        if (!output.is_open()) Fail("cannot write '" + temp.string() + "'");
        output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        output.flush();
        if (!output) Fail("short write to '" + temp.string() + "'");
    }
    std::error_code error;
    fs::rename(temp, path, error);
    if (error) {
        fs::remove(temp, error);
        Fail("cannot replace '" + path.string() + "'");
    }
}

std::optional<std::int64_t> ParseVersion(const std::string& text) {
    std::int64_t value = 0;
    const char* end = text.data() + text.size();
    const auto [stop, code] = std::from_chars(text.data(), end, value);
    if (code != std::errc() || stop != end || value < 1) return std::nullopt;
    return value;
}

}  // namespace

ContentStore::ContentStore(fs::path root) : root_(std::move(root)) {}

fs::path ContentStore::VersionDir(std::int64_t version) const {
    return root_ / "versions" / std::to_string(version);
}

fs::path ContentStore::AssetPath(const std::string& sha256) const {
    if (!IsSha256Hex(sha256)) Fail("bad asset hash");
    return root_ / "assets" / (sha256 + ".png");
}

bool ContentStore::HasAsset(const std::string& sha256) const {
    if (!IsSha256Hex(sha256)) return false;
    std::error_code error;
    return fs::is_regular_file(AssetPath(sha256), error);
}

std::optional<std::int64_t> ContentStore::ReadPointer(const char* name) const {
    std::ifstream input(root_ / name);
    if (!input.is_open()) return std::nullopt;
    std::string text;
    std::getline(input, text);
    return ParseVersion(text);
}

void ContentStore::WritePointer(const char* name, std::int64_t version) {
    std::error_code error;
    fs::create_directories(root_, error);
    WriteFileAtomic(root_ / name, std::to_string(version) + "\n");
}

std::vector<std::int64_t> ContentStore::Versions() const {
    std::vector<std::int64_t> versions;
    std::error_code error;
    const fs::path directory = root_ / "versions";
    if (!fs::is_directory(directory, error)) return versions;
    for (const auto& entry : fs::directory_iterator(directory, error)) {
        if (!entry.is_directory()) continue;
        const auto version = ParseVersion(entry.path().filename().string());
        if (version.has_value()) versions.push_back(*version);
    }
    std::sort(versions.begin(), versions.end());
    return versions;
}

ValidatedBundle ContentStore::Validate(const json& bundle) const {
    return ValidateBundle(bundle, [this](const std::string& sha256) {
        return HasAsset(sha256);
    });
}

std::optional<std::int64_t> ContentStore::Active() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return ReadPointer("active");
}

std::optional<std::int64_t> ContentStore::LastGood() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return ReadPointer("last_good");
}

void ContentStore::MarkLastGood(std::int64_t version) {
    const std::lock_guard<std::mutex> lock(mutex_);
    WritePointer("last_good", version);
}

std::string ContentStore::ReadBundleText(std::int64_t version) const {
    return ReadWholeFile(VersionDir(version) / "bundle.json");
}

ValidatedBundle ContentStore::LoadValidated(std::int64_t version) const {
    const json bundle = json::parse(ReadBundleText(version), nullptr, false);
    if (bundle.is_discarded()) {
        Fail("version " + std::to_string(version) + " is not valid JSON");
    }
    ValidatedBundle validated = Validate(bundle);
    if (validated.content_version != version) {
        Fail("version " + std::to_string(version) + " holds content_version "
             + std::to_string(validated.content_version));
    }
    return validated;
}

std::int64_t ContentStore::Stage(json bundle) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (!bundle.is_object()) Fail("bundle must be an object");

    const std::vector<std::int64_t> existing = Versions();
    const std::int64_t next = existing.empty() ? 1 : existing.back() + 1;
    const auto claimed = bundle.find("content_version");
    if (claimed != bundle.end() && !claimed->is_null()
        && !(claimed->is_number_integer() && claimed->get<std::int64_t>() == next)) {
        Fail("content_version must be omitted or " + std::to_string(next));
    }
    bundle["content_version"] = next;

    const std::string text = bundle.dump();
    if (text.size() > kMaxBundleBytes) Fail("bundle is too large");
    const ValidatedBundle validated = Validate(bundle);
    (void)validated;

    json assets = json::array();
    for (const json& item : bundle["catalogue"]["items"]) {
        const json& asset = item["asset"];
        std::vector<std::string> paths = {asset.value("path", "")};
        if (asset.contains("masks")) {
            for (const json& mask : asset["masks"]) paths.push_back(mask.get<std::string>());
        }
        const std::string prefix = kContentAssetPrefix;
        for (const std::string& path : paths) {
            if (path.starts_with(prefix)) assets.push_back(path.substr(prefix.size()));
        }
    }

    const fs::path staging = root_ / "versions" / (".staging-" + std::to_string(next));
    std::error_code error;
    fs::remove_all(staging, error);
    fs::create_directories(staging, error);
    if (error) Fail("cannot create '" + staging.string() + "'");
    try {
        WriteFileAtomic(staging / "bundle.json", text);
        const json manifest = {{"content_version", next},
                               {"bundle_sha256", Sha256Hex(text)},
                               {"bytes", text.size()},
                               {"created_at", static_cast<std::int64_t>(std::time(nullptr))},
                               {"assets", assets}};
        WriteFileAtomic(staging / "manifest.json", manifest.dump());
        fs::rename(staging, VersionDir(next));
    } catch (...) {
        fs::remove_all(staging, error);
        throw;
    }
    return next;
}

void ContentStore::Activate(std::int64_t version) {
    const std::lock_guard<std::mutex> lock(mutex_);
    const std::vector<std::int64_t> existing = Versions();
    if (std::find(existing.begin(), existing.end(), version) == existing.end()) {
        Fail("no such version " + std::to_string(version));
    }
    (void)LoadValidated(version);
    const std::optional<std::int64_t> current = ReadPointer("active");
    if (current.has_value() && *current != version) WritePointer("previous", *current);
    WritePointer("active", version);
}

std::int64_t ContentStore::Rollback() {
    const std::lock_guard<std::mutex> lock(mutex_);
    const std::optional<std::int64_t> previous = ReadPointer("previous");
    if (!previous.has_value()) Fail("nothing to roll back to");
    (void)LoadValidated(*previous);
    const std::optional<std::int64_t> current = ReadPointer("active");
    if (current.has_value()) WritePointer("previous", *current);
    WritePointer("active", *previous);
    return *previous;
}

std::vector<VersionInfo> ContentStore::List() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    const std::optional<std::int64_t> active = ReadPointer("active");
    const std::optional<std::int64_t> last_good = ReadPointer("last_good");
    std::vector<VersionInfo> infos;
    for (const std::int64_t version : Versions()) {
        infos.push_back(VersionInfo{version, active == version, last_good == version});
    }
    return infos;
}

std::string ContentStore::PutAsset(const std::string& bytes) {
    if (bytes.size() > kMaxAssetBytes) Fail("asset is too large");
    if (bytes.size() < kPngSignatureSize
        || bytes.compare(0, kPngSignatureSize, kPngSignature, kPngSignatureSize) != 0) {
        Fail("asset is not a PNG");
    }
    const std::string sha256 = Sha256Hex(bytes);
    if (!IsSha256Hex(sha256)) Fail("cannot hash asset");

    const std::lock_guard<std::mutex> lock(mutex_);
    if (HasAsset(sha256)) return sha256;
    std::error_code error;
    fs::create_directories(root_ / "assets", error);
    WriteFileAtomic(AssetPath(sha256), bytes);
    return sha256;
}

std::string ValidateBundleFile(const fs::path& bundle_file, const fs::path& store_root) {
    try {
        const json bundle = json::parse(ReadWholeFile(bundle_file), nullptr, false);
        if (bundle.is_discarded()) return "not valid JSON";
        const ContentStore store(store_root);
        (void)ValidateBundle(bundle, [&store](const std::string& sha256) {
            return store.HasAsset(sha256);
        });
        return {};
    } catch (const std::exception& error) {
        return error.what();
    }
}

}  // namespace uni::content
