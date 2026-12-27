// Single translation unit that provides doctest's main(). All other test files
// in tests/unit/ just include <doctest/doctest.h> and add TEST_CASEs.
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>
#include <database.hpp>
#include <filesystem>
#include <system_error>

// INFO: Open an in-memory DB once so lobby/auth controller tests can exercise
//       DB-backed paths without a real file.
namespace {
struct TestDBInit {
    TestDBInit() {
        (void)Database::Get().Open(":memory:");
        // 32 zero bytes, base64-encoded, a fixed key is fine for tests, it
        // never needs to match anything outside this process.
        setenv("CHAT_DM_KEY", "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=", 1);
    }
} g_db_init;
}

namespace {
namespace fs = std::filesystem;

fs::path ExecutablePath(const char* invoked_as) {
    std::error_code error;
    const fs::path linux_link = fs::read_symlink("/proc/self/exe", error);
    if (!error) return linux_link;
    const fs::path resolved = fs::weakly_canonical(fs::absolute(invoked_as, error), error);
    return error ? fs::path{} : resolved;
}

// INFO: tests read the tree through relative paths, so they must run from the
//       tree that built the binary, not from whichever one the caller is in.
//       A binary outside any source tree leaves the working directory alone.
void EnterSourceTree(const char* invoked_as) {
    std::error_code error;
    fs::path directory = ExecutablePath(invoked_as).parent_path();
    while (!directory.empty()) {
        if (fs::is_regular_file(directory / "CMakeLists.txt", error) &&
            fs::is_directory(directory / "mods", error)) {
            fs::current_path(directory, error);
            return;
        }
        if (directory == directory.parent_path()) return;
        directory = directory.parent_path();
    }
}
}  // namespace

int main(int argc, char** argv) {
    EnterSourceTree(argv[0]);
    return doctest::Context(argc, argv).run();
}
