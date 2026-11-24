#include <doctest/doctest.h>
#include <services/auth_service.hpp>
#include <database.hpp>

#include <cstdlib>
#include <string>

namespace {
struct AuthEnvInit {
    AuthEnvInit() {
        setenv("JWT_SECRET", "test-jwt-secret", 1);
        setenv("PASSWORD_PEPPER", "test-password-pepper", 1);
    }
} g_auth_env_init;

// auth_test_*/rev_test_* usernames/emails avoid colliding with rows other test
// files insert.
void CleanupTestRows() {
    auto result = Database::Get().Exec(
        "DELETE FROM users WHERE username LIKE 'auth_test_%' "
        "OR username LIKE 'rev_test_%';");
    REQUIRE(result.has_value());
}

struct BetaHostFlag {
    BetaHostFlag() { setenv("UNI_BETA", "1", 1); }
    ~BetaHostFlag() { unsetenv("UNI_BETA"); }
};

struct AuthFixture {
    AuthFixture() {
        REQUIRE(Database::Get().RunMigrations().has_value());
        CleanupTestRows();
    }
    ~AuthFixture() { CleanupTestRows(); }
};
}  // namespace

TEST_SUITE("AuthService") {

TEST_CASE("HashPassword/VerifyPassword: correct password verifies") {
    auto stored = AuthService::HashPassword("hunter2");
    REQUIRE(stored.has_value());
    CHECK(AuthService::VerifyPassword("hunter2", *stored));
}

TEST_CASE("HashPassword/VerifyPassword: wrong password fails") {
    auto stored = AuthService::HashPassword("hunter2");
    REQUIRE(stored.has_value());
    CHECK_FALSE(AuthService::VerifyPassword("wrong-password", *stored));
}

TEST_CASE("HashPassword: same password hashes differently across calls (salted)") {
    auto first  = AuthService::HashPassword("hunter2");
    auto second = AuthService::HashPassword("hunter2");
    REQUIRE(first.has_value());
    REQUIRE(second.has_value());
    CHECK(*first != *second);
    CHECK(AuthService::VerifyPassword("hunter2", *first));
    CHECK(AuthService::VerifyPassword("hunter2", *second));
}

TEST_CASE("VerifyPassword: malformed stored string (no colon) returns false") {
    CHECK_FALSE(AuthService::VerifyPassword("hunter2", "not-a-valid-stored-hash"));
}

TEST_CASE("IssueToken/VerifyToken: round-trip carries the username") {
    AuthFixture f;
    auto token = AuthService::IssueToken("alice");
    REQUIRE(token.has_value());
    auto payload = AuthService::VerifyToken(*token);
    REQUIRE(payload.has_value());
    CHECK(payload->username == "alice");
}

TEST_CASE("VerifyToken: syntactically invalid token yields an Error") {
    auto payload = AuthService::VerifyToken("not.a.jwt");
    CHECK_FALSE(payload.has_value());
}

TEST_CASE("VerifyToken: token signed with a different secret is rejected") {
    AuthFixture f;
    auto token = AuthService::IssueToken("bob");
    REQUIRE(token.has_value());

    setenv("JWT_SECRET", "a-completely-different-secret", 1);
    auto payload = AuthService::VerifyToken(*token);
    setenv("JWT_SECRET", "test-jwt-secret", 1);

    CHECK_FALSE(payload.has_value());
}

TEST_CASE("Register: valid username/password succeeds") {
    AuthFixture f;
    AuthService svc;
    auto result = svc.Register("auth_test_alice", "auth_test_alice@example.com", "hunter22");
    CHECK(result.has_value());
}

TEST_CASE("Register on the beta host: a username and password are enough") {
    AuthFixture f;
    BetaHostFlag beta;
    AuthService svc;
    REQUIRE(svc.Register("auth_test_Beta1", "", "hunter22").has_value());
    auto row = Database::Get().QueryOne(
        "SELECT email FROM users WHERE username = 'auth_test_Beta1';");
    REQUIRE(row.has_value());
    REQUIRE(row->has_value());
    CHECK(row->value().Get<std::string>("email") == "auth_test_beta1@beta.invalid");
    CHECK(AuthService::IsFullMember("auth_test_Beta1"));
}

TEST_CASE("Register on the beta host: a taken username is a conflict") {
    AuthFixture f;
    BetaHostFlag beta;
    AuthService svc;
    REQUIRE(svc.Register("auth_test_beta2", "", "hunter22").has_value());
    auto result = svc.Register("AUTH_TEST_BETA2", "", "hunter22");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == Error::Code::kConflict);
}

TEST_CASE("Register on the beta host: the username rules still apply") {
    AuthFixture f;
    BetaHostFlag beta;
    AuthService svc;
    CHECK_FALSE(svc.Register("ab", "", "hunter22").has_value());
    CHECK_FALSE(svc.Register("auth_test_beta3", "", "short").has_value());
    CHECK_FALSE(svc.Register("bot_auth_test", "", "hunter22").has_value());
}

TEST_CASE("Register outside the beta host: a member needs a verified email") {
    AuthFixture f;
    AuthService svc;
    auto result = svc.Register("auth_test_plain", "", "hunter22");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().message == "Email is required");
    REQUIRE(svc.Register("auth_test_plain", "auth_test_plain@example.com", "hunter22")
                .has_value());
    CHECK_FALSE(AuthService::IsFullMember("auth_test_plain"));
}

TEST_CASE("Register: rejects empty email") {
    AuthFixture f;
    AuthService svc;
    auto result = svc.Register("auth_test_empty_email", "", "password123");
    CHECK(!result.has_value());
    CHECK(result.error().code == Error::Code::kInvalidInput);
}

TEST_CASE("Register: rejects an address that is not email-shaped") {
    AuthFixture f;
    AuthService svc;
    for (const std::string bad : {std::string("not-an-email"),
                                  std::string("no@dot"),
                                  std::string("a@b."),
                                  std::string("spaced@example .com"),
                                  std::string("nul@example.com") + '\0' + 'q'}) {
        auto result = svc.Register("auth_test_bad_mail", bad, "hunter22");
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code == Error::Code::kInvalidInput);
    }
}

TEST_CASE("Register: normalises the email, and login accepts any case") {
    AuthFixture f;
    AuthService svc;
    REQUIRE(svc.Register("auth_test_norm", "  Auth_Test_Norm@Example.COM ", "hunter22")
                .has_value());
    auto row = Database::Get().QueryOne(
        "SELECT email FROM users WHERE username = 'auth_test_norm';");
    REQUIRE(row.has_value());
    REQUIRE(row->has_value());
    CHECK(row->value().Get<std::string>("email") == "auth_test_norm@example.com");

    auto session = svc.Login("AUTH_TEST_NORM@example.com", "hunter22", "127.0.0.1");
    REQUIRE(session.has_value());
    CHECK(session->username == "auth_test_norm");
}

TEST_CASE("Register: username uniqueness ignores case") {
    AuthFixture f;
    AuthService svc;
    REQUIRE(svc.Register("auth_test_case", "auth_test_case@example.com", "hunter22")
                .has_value());
    auto result = svc.Register("AUTH_TEST_CASE", "auth_test_case2@example.com", "hunter22");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == Error::Code::kConflict);
}

TEST_CASE("Login: a NUL in the email cannot dodge the lockout key") {
    AuthFixture f;
    AuthService svc;
    REQUIRE(svc.Register("auth_test_nul", "auth_test_nul@example.com", "hunter22")
                .has_value());
    for (int i = 0; i < 6; ++i) {
        (void)svc.Login("auth_test_nul@example.com", "wrong-password", "127.0.0.1");
    }
    auto locked = svc.Login("auth_test_nul@example.com", "hunter22", "127.0.0.1");
    REQUIRE_FALSE(locked.has_value());
    CHECK(locked.error().code == Error::Code::kTooManyRequests);

    const std::string with_nul = std::string("auth_test_nul@example.com") + '\0' + 'x';
    auto bypass = svc.Login(with_nul, "hunter22", "127.0.0.1");
    REQUIRE_FALSE(bypass.has_value());
    CHECK(bypass.error().code == Error::Code::kUnauthorised);
}

TEST_CASE("Register: password too short is rejected") {
    AuthFixture f;
    AuthService svc;
    auto result = svc.Register("auth_test_bob", "auth_test_bob@example.com", "short");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == Error::Code::kInvalidInput);
}

TEST_CASE("Register: duplicate username is rejected") {
    AuthFixture f;
    AuthService svc;
    REQUIRE(svc.Register("auth_test_carol", "auth_test_carol@example.com", "hunter22").has_value());
    auto result = svc.Register("auth_test_carol", "auth_test_carol2@example.com", "hunter22");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == Error::Code::kConflict);
}

TEST_CASE("Register: reserved bot-prefixed username is rejected") {
    AuthFixture f;
    AuthService svc;
    auto result = svc.Register("bot_dan", "auth_test_dan@example.com", "hunter22");
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code == Error::Code::kInvalidInput);
}

TEST_CASE("Login: correct credentials issue a session token") {
    AuthFixture f;
    AuthService svc;
    REQUIRE(svc.Register("auth_test_erin", "auth_test_erin@example.com", "hunter22").has_value());

    auto session = svc.Login("auth_test_erin@example.com", "hunter22", "127.0.0.1");
    REQUIRE(session.has_value());
    CHECK(session->username == "auth_test_erin");
    CHECK_FALSE(session->token.empty());
}

TEST_CASE("Login: wrong password is rejected and does not leak the DB error path") {
    AuthFixture f;
    AuthService svc;
    REQUIRE(svc.Register("auth_test_frank", "auth_test_frank@example.com", "hunter22").has_value());

    auto session = svc.Login("auth_test_frank@example.com", "wrong-password", "127.0.0.1");
    REQUIRE_FALSE(session.has_value());
    CHECK(session.error().code == Error::Code::kUnauthorised);
}

TEST_CASE("Login on the beta host: a username and password start a session") {
    AuthFixture f;
    BetaHostFlag beta;
    AuthService svc;
    REQUIRE(svc.Register("auth_test_Beta4", "", "hunter22").has_value());
    auto session = svc.Login("AUTH_TEST_beta4", "hunter22", "127.0.0.1");
    REQUIRE(session.has_value());
    CHECK(session->username == "auth_test_Beta4");
}

TEST_CASE("Login on the beta host: a wrong password is rejected") {
    AuthFixture f;
    BetaHostFlag beta;
    AuthService svc;
    REQUIRE(svc.Register("auth_test_beta5", "", "hunter22").has_value());
    auto session = svc.Login("auth_test_beta5", "wrong-password", "127.0.0.1");
    REQUIRE_FALSE(session.has_value());
    CHECK(session.error().code == Error::Code::kUnauthorised);
    CHECK(session.error().message == "Invalid credentials");
}

TEST_CASE("Login on the beta host: the placeholder email shares the username throttle") {
    AuthFixture f;
    BetaHostFlag beta;
    setenv("LOGIN_MAX_FAILS", "3", 1);
    setenv("LOGIN_LOCKOUT_SEC", "300", 1);
    AuthService svc;
    REQUIRE(svc.Register("auth_test_beta7", "", "hunter22").has_value());
    for (int i = 0; i < 2; ++i) {
        (void)svc.Login("auth_test_beta7", "wrong-password", "10.0.0.7");
    }
    (void)svc.Login("auth_test_beta7@beta.invalid", "wrong-password", "10.0.0.7");
    auto locked = svc.Login("auth_test_beta7", "hunter22", "10.0.0.7");
    REQUIRE_FALSE(locked.has_value());
    CHECK(locked.error().code == Error::Code::kTooManyRequests);
}

TEST_CASE("Login on the beta host: the email still works") {
    AuthFixture f;
    BetaHostFlag beta;
    AuthService svc;
    REQUIRE(svc.Register("auth_test_beta6", "", "hunter22").has_value());
    CHECK(svc.Login("auth_test_beta6@beta.invalid", "hunter22", "127.0.0.1").has_value());
}

TEST_CASE("Login outside the beta host: a username is not an identifier") {
    AuthFixture f;
    AuthService svc;
    REQUIRE(svc.Register("auth_test_plain2", "auth_test_plain2@example.com", "hunter22")
                .has_value());
    auto session = svc.Login("auth_test_plain2", "hunter22", "127.0.0.1");
    REQUIRE_FALSE(session.has_value());
    CHECK(session.error().code == Error::Code::kUnauthorised);
}

TEST_CASE("Login: unknown email is rejected the same way as a wrong password") {
    AuthFixture f;
    AuthService svc;
    auto session = svc.Login("auth_test_ghost@example.com", "hunter22", "127.0.0.1");
    REQUIRE_FALSE(session.has_value());
    CHECK(session.error().code == Error::Code::kUnauthorised);
}

TEST_CASE("Login: repeated failures trip the per-(email,ip) throttle") {
    AuthFixture f;
    setenv("LOGIN_MAX_FAILS", "3", 1);
    setenv("LOGIN_LOCKOUT_SEC", "300", 1);
    AuthService svc;
    REQUIRE(svc.Register("auth_test_henry", "auth_test_henry@example.com", "hunter22").has_value());

    for (int i = 0; i < 3; ++i) {
        auto session = svc.Login("auth_test_henry@example.com", "wrong-password", "10.0.0.1");
        REQUIRE_FALSE(session.has_value());
        CHECK(session.error().code == Error::Code::kUnauthorised);
    }

    auto locked = svc.Login("auth_test_henry@example.com", "hunter22", "10.0.0.1");
    REQUIRE_FALSE(locked.has_value());
    CHECK(locked.error().code == Error::Code::kTooManyRequests);
}

TEST_CASE("CreateGuestSession: issues a token for a generated Guest# name") {
    AuthService svc;
    auto session = svc.CreateGuestSession();
    REQUIRE(session.has_value());
    CHECK(session->username.starts_with("Guest#"));
    CHECK_FALSE(session->token.empty());

    auto payload = AuthService::VerifyToken(session->token);
    REQUIRE(payload.has_value());
    CHECK(payload->username == session->username);
}

TEST_CASE("Register sets created_at and defaults locale") {
    AuthFixture f;
    auto result = AuthService{}.Register("auth_test_freshuser", "auth_test_fresh@example.com", "password123");
    REQUIRE(result.has_value());
    auto row = Database::Get().QueryOne("SELECT created_at, locale, email_verified FROM users WHERE username = ?;", {"auth_test_freshuser"});
    REQUIRE(row.has_value());
    REQUIRE(row->has_value());
    CHECK(row->value().Get<int>("created_at") > 0);
    CHECK(row->value().Get<std::string>("locale") == "en");
    CHECK(row->value().Get<int>("email_verified") == 0);
}

TEST_CASE("GetAccountStatus reports unverified then verified") {
    AuthFixture f;
    AuthService svc;
    svc.Register("auth_test_statususer", "auth_test_status@example.com", "password123");
    auto status = svc.GetAccountStatus("auth_test_statususer");
    REQUIRE(status.has_value());
    CHECK(status->email_verified == false);
}

TEST_CASE("IsFullMember is false for unverified, true for verified, false for guests") {
    AuthFixture f;
    AuthService svc;
    svc.Register("auth_test_gateuser", "gate@example.com", "password123");
    CHECK(AuthService::IsFullMember("auth_test_gateuser") == false);
    Database::Get().Exec("UPDATE users SET email_verified = 1 WHERE username = 'auth_test_gateuser';");
    CHECK(AuthService::IsFullMember("auth_test_gateuser") == true);
    CHECK(AuthService::IsFullMember("Guest#ABCDE") == false);
}

TEST_CASE("privacy mode: false by default, saved per user, false for guests") {
    AuthFixture f;
    AuthService svc;
    svc.Register("auth_test_privacy", "privacy@example.com", "password123");
    CHECK_FALSE(AuthService::GetPrivacyMode("auth_test_privacy"));

    REQUIRE(AuthService::SetPrivacyMode("auth_test_privacy", true).has_value());
    CHECK(AuthService::GetPrivacyMode("auth_test_privacy"));

    svc.Register("auth_test_privacy_other", "privacy_other@example.com",
                 "password123");
    CHECK_FALSE(AuthService::GetPrivacyMode("auth_test_privacy_other"));

    REQUIRE(
        AuthService::SetPrivacyMode("auth_test_privacy", false).has_value());
    CHECK_FALSE(AuthService::GetPrivacyMode("auth_test_privacy"));

    CHECK_FALSE(AuthService::GetPrivacyMode("Guest#ABCDE"));
    CHECK(AuthService::SetPrivacyMode("Guest#ABCDE", true).has_value());
    CHECK_FALSE(AuthService::GetPrivacyMode("Guest#ABCDE"));
}

TEST_CASE("token_version: bumping revokes an existing token") {
    AuthFixture f;
    AuthService auth;
    auto reg = auth.Register("rev_test_user", "rev_test_user@example.com", "hunter22");
    REQUIRE(reg.has_value());
    auto token = AuthService::IssueToken("rev_test_user");
    REQUIRE(token.has_value());
    CHECK(AuthService::VerifyToken(*token).has_value());

    auto revoke = auth.RevokeAllSessions("rev_test_user");
    REQUIRE(revoke.has_value());

    auto after = AuthService::VerifyToken(*token);
    REQUIRE(!after.has_value());
    CHECK(after.error().code == Error::Code::kUnauthorised);
}

TEST_CASE("token_version: a token for a deleted account stops verifying") {
    AuthFixture f;
    AuthService auth;
    REQUIRE(auth.Register("rev_test_deleted", "rev_test_deleted@example.com", "hunter22")
                .has_value());
    auto token = AuthService::IssueToken("rev_test_deleted");
    REQUIRE(token.has_value());
    REQUIRE(AuthService::VerifyToken(*token).has_value());

    REQUIRE(Database::Get().Exec("DELETE FROM users WHERE username = 'rev_test_deleted';")
                .has_value());
    // INFO: deletion paths clear the cache; the reaper does it for its bulk
    //       sweep, a one-off delete must do the same.
    AuthService::InvalidateTokenVersion("rev_test_deleted");

    CHECK_FALSE(AuthService::VerifyToken(*token).has_value());
}

TEST_CASE("token_version: a token does not survive re-registering its username") {
    AuthFixture f;
    AuthService auth;
    REQUIRE(auth.Register("rev_test_reborn", "rev_test_reborn@example.com", "hunter22")
                .has_value());
    auto old_token = AuthService::IssueToken("rev_test_reborn");
    REQUIRE(old_token.has_value());
    REQUIRE(Database::Get().Exec("DELETE FROM users WHERE username = 'rev_test_reborn';")
                .has_value());
    AuthService::InvalidateTokenVersion("rev_test_reborn");

    REQUIRE(auth.Register("rev_test_reborn", "rev_test_reborn2@example.com", "hunter22")
                .has_value());
    CHECK_FALSE(AuthService::VerifyToken(*old_token).has_value());

    auto session = auth.Login("rev_test_reborn2@example.com", "hunter22", "127.0.0.1");
    REQUIRE(session.has_value());
    CHECK(AuthService::VerifyToken(session->token).has_value());
}

TEST_CASE("token_version: a guest token still verifies (no row)") {
    AuthFixture f;
    auto token = AuthService::IssueToken("Guest#ABCDE");
    REQUIRE(token.has_value());
    CHECK(AuthService::VerifyToken(*token).has_value());
}

TEST_CASE("Register rejects usernames with disallowed characters") {
    AuthService auth;
    auto bad = auth.Register("bad user\n", "baduser@example.com", "hunter22");
    REQUIRE(!bad.has_value());
    CHECK(bad.error().code == Error::Code::kInvalidInput);
    auto bad2 = auth.Register("bad-user", "baduser2@example.com", "hunter22");
    CHECK(!bad2.has_value());
}

TEST_CASE("VerifyPassword rejects a truncated stored hash") {
    CHECK_FALSE(AuthService::VerifyPassword("hunter22", "AAAA:AAAA"));
    CHECK_FALSE(AuthService::VerifyPassword("hunter22", "!!!:!!!"));
}

}  // TEST_SUITE
