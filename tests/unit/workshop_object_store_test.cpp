#include <doctest/doctest.h>

#include <workshop/object_store.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

class ScratchDirectory {
public:
    explicit ScratchDirectory(const std::string& name) {
        static std::size_t counter = 0;
        path_ = fs::temp_directory_path() /
                ("uni_workshop_object_" + name + "_" + std::to_string(++counter));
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

std::vector<std::uint8_t> Key(std::uint8_t seed) {
    std::vector<std::uint8_t> key(32);
    for (std::size_t i = 0; i < key.size(); ++i) {
        key[i] = static_cast<std::uint8_t>(seed + i);
    }
    return key;
}

}  // namespace

TEST_CASE("workshop object store: encrypts, stores and fetches a bundle") {
    ScratchDirectory scratch("roundtrip");
    workshop::WorkshopObjectStore store(scratch.path(), Key(1));
    const std::string body = R"({"format_version":"1.0.0","files":{}})";

    const auto stored = store.Put("author:mod", 7, "1.0.0", body);
    REQUIRE(stored.has_value());
    CHECK(stored->hash.size() == 64);
    CHECK(stored->bytes == body.size());
    CHECK(fs::exists(scratch.path() / stored->storage_key));

    const auto fetched = store.Fetch("author:mod", 7, "1.0.0", stored->hash);
    REQUIRE(fetched.has_value());
    CHECK(*fetched == body);
}

TEST_CASE("workshop object store: fails closed on a wrong key, version or hash") {
    ScratchDirectory scratch("closed");
    workshop::WorkshopObjectStore store(scratch.path(), Key(1));
    const std::string body = "bundle-body";
    const auto stored = store.Put("author:mod", 7, "1.0.0", body);
    REQUIRE(stored.has_value());

    workshop::WorkshopObjectStore wrong_key(scratch.path(), Key(9));
    CHECK_FALSE(wrong_key.Fetch("author:mod", 7, "1.0.0", stored->hash).has_value());
    CHECK_FALSE(store.Fetch("author:mod", 7, "2.0.0", stored->hash).has_value());
    CHECK_FALSE(store.Fetch("author:mod", 8, "1.0.0", stored->hash).has_value());
    CHECK_FALSE(store.Fetch("author:mod", 7, "1.0.0", "deadbeef").has_value());
}

TEST_CASE("workshop object store: a tampered object is rejected") {
    ScratchDirectory scratch("tamper");
    workshop::WorkshopObjectStore store(scratch.path(), Key(1));
    const auto stored = store.Put("author:mod", 7, "1.0.0", "bundle-body");
    REQUIRE(stored.has_value());

    const fs::path file = scratch.path() / stored->storage_key;
    std::string text;
    {
        std::ifstream in(file, std::ios::binary);
        REQUIRE(in.good());
        text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    REQUIRE(text.size() > 20);
    text[text.size() / 2] = text[text.size() / 2] == 'A' ? 'B' : 'A';
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        REQUIRE(out.good());
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
    }
    CHECK_FALSE(store.Fetch("author:mod", 7, "1.0.0", stored->hash).has_value());
}
