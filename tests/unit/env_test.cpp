#include <doctest/doctest.h>
#include <common/boot_config.hpp>
#include <common/env.hpp>
#include <common/runtime_config.hpp>
#include <filesystem>
#include <fstream>
#include <cstdlib>

TEST_SUITE("Env") {
TEST_CASE("Flag returns true only for \"1\"") {
    setenv("UNI_TEST_FLAG", "1", 1);
    CHECK(Env::Flag("UNI_TEST_FLAG"));
    setenv("UNI_TEST_FLAG", "true", 1);
    CHECK_FALSE(Env::Flag("UNI_TEST_FLAG"));
    setenv("UNI_TEST_FLAG", "0", 1);
    CHECK_FALSE(Env::Flag("UNI_TEST_FLAG"));
    unsetenv("UNI_TEST_FLAG");
}
TEST_CASE("WarnOnDivergentEnvCopy warns only when two existing copies differ") {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "uni_env_copy_test";
    fs::remove_all(dir);
    fs::create_directories(dir);
    std::ofstream(dir / "a.env") << "PORT=1\n";
    std::ofstream(dir / "same.env") << "PORT=1\n";
    std::ofstream(dir / "other.env") << "PORT=2\n";
    CHECK_FALSE(Env::WarnOnDivergentEnvCopy(dir / "a.env", dir / "same.env"));
    CHECK(Env::WarnOnDivergentEnvCopy(dir / "a.env", dir / "other.env"));
    CHECK_FALSE(Env::WarnOnDivergentEnvCopy(dir / "a.env", dir / "missing.env"));
    CHECK_FALSE(Env::WarnOnDivergentEnvCopy(dir / "a.env", dir / "a.env"));
    fs::remove_all(dir);
}
TEST_CASE("runtime config reports the workshop switch without secret values") {
    setenv("UNI_WORKSHOP_DIR", "/tmp/uni-workshop", 1);
    unsetenv("WORKSHOP_BUNDLE_KEY");
    auto config = BuildRuntimeConfig();
    CHECK(config["workshop_dir_set"] == true);
    CHECK(config["workshop_key_set"] == false);
    CHECK(config["workshop_enabled"] == false);
    setenv("WORKSHOP_BUNDLE_KEY", "super-secret-key-value", 1);
    config = BuildRuntimeConfig();
    CHECK(config["workshop_enabled"] == true);
    CHECK(config.dump().find("super-secret-key-value") == std::string::npos);
    unsetenv("UNI_WORKSHOP_DIR");
    unsetenv("WORKSHOP_BUNDLE_KEY");
}
TEST_CASE("Flag returns false when unset") {
    unsetenv("UNI_TEST_FLAG");
    CHECK_FALSE(Env::Flag("UNI_TEST_FLAG"));
}
}  // TEST_SUITE

TEST_SUITE("BootConfig") {
TEST_CASE("rejects a short JWT secret") {
    setenv("JWT_SECRET", "short", 1);
    setenv("PASSWORD_PEPPER", "pepper", 1);
    setenv("EMAIL_MODE", "dev", 1);
    CHECK_THROWS_AS(ValidateBootConfigOrThrow(), std::runtime_error);
}
TEST_CASE("accepts a dev configuration") {
    setenv("JWT_SECRET", std::string(32, 'a').c_str(), 1);
    setenv("PASSWORD_PEPPER", "pepper", 1);
    setenv("EMAIL_MODE", "dev", 1);
    unsetenv("UNI_ENV");
    CHECK_NOTHROW(ValidateBootConfigOrThrow());
}
TEST_CASE("rejects a short publish token and accepts a long or absent one") {
    setenv("JWT_SECRET", std::string(32, 'a').c_str(), 1);
    setenv("PASSWORD_PEPPER", "pepper", 1);
    setenv("EMAIL_MODE", "dev", 1);
    unsetenv("UNI_ENV");
    setenv("UNI_PUBLISH_TOKEN", "too-short", 1);
    CHECK_THROWS_AS(ValidateBootConfigOrThrow(), std::runtime_error);
    setenv("UNI_PUBLISH_TOKEN", std::string(32, 't').c_str(), 1);
    CHECK_NOTHROW(ValidateBootConfigOrThrow());
    unsetenv("UNI_PUBLISH_TOKEN");
    CHECK_NOTHROW(ValidateBootConfigOrThrow());
}
TEST_CASE("rejects production without live email") {
    setenv("JWT_SECRET", std::string(32, 'a').c_str(), 1);
    setenv("PASSWORD_PEPPER", "pepper", 1);
    setenv("EMAIL_MODE", "dev", 1);
    setenv("UNI_ENV", "production", 1);
    CHECK_THROWS_AS(ValidateBootConfigOrThrow(), std::runtime_error);
    unsetenv("UNI_ENV");
}
TEST_CASE("accepts production with dev email only on the beta host") {
    setenv("JWT_SECRET", std::string(32, 'a').c_str(), 1);
    setenv("PASSWORD_PEPPER", "pepper", 1);
    setenv("EMAIL_MODE", "dev", 1);
    setenv("UNI_ENV", "production", 1);
    unsetenv("UNI_BETA");
    CHECK_THROWS_AS(ValidateBootConfigOrThrow(), std::runtime_error);
    setenv("UNI_BETA", "1", 1);
    CHECK_NOTHROW(ValidateBootConfigOrThrow());
    unsetenv("UNI_BETA");
    unsetenv("UNI_ENV");
}
TEST_CASE("rejects the beta host with live email") {
    setenv("JWT_SECRET", std::string(32, 'a').c_str(), 1);
    setenv("PASSWORD_PEPPER", "pepper", 1);
    setenv("EMAIL_MODE", "live", 1);
    setenv("EMAIL_KEY", "key", 1);
    setenv("UNI_BETA", "1", 1);
    unsetenv("UNI_ENV");
    CHECK_THROWS_AS(ValidateBootConfigOrThrow(), std::runtime_error);
    setenv("UNI_ENV", "production", 1);
    CHECK_THROWS_AS(ValidateBootConfigOrThrow(), std::runtime_error);
    unsetenv("UNI_BETA");
    unsetenv("UNI_ENV");
}
TEST_CASE("rejects production with a fixed random seed") {
    setenv("JWT_SECRET", std::string(32, 'a').c_str(), 1);
    setenv("PASSWORD_PEPPER", "pepper", 1);
    setenv("EMAIL_MODE", "live", 1);
    setenv("EMAIL_KEY", "key", 1);
    setenv("UNI_ENV", "production", 1);
    unsetenv("UNI_SEED");
    CHECK_NOTHROW(ValidateBootConfigOrThrow());
    setenv("UNI_SEED", "42", 1);
    CHECK_THROWS_AS(ValidateBootConfigOrThrow(), std::runtime_error);
    unsetenv("UNI_SEED");
    unsetenv("UNI_ENV");
}
}  // TEST_SUITE
