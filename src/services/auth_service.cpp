#include <services/auth_service.hpp>
#include <common/crypto_pool.hpp>
#include <common/env.hpp>
#include <common/contract.hpp>
#include <common/bot_names.hpp>
#include <openssl/rand.h>
#include <jwt-cpp/jwt.h>
#include <jwt-cpp/traits/nlohmann-json/defaults.h>
#include <logger.hpp>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <stdexcept>
#include <unordered_map>

namespace {

// INFO: Env-once cache (backend-perf Task 9): `Env::Get` costs a getenv +
//       a heap allocation per call. Steady-state calls do one getenv and a
//       compare with no allocation; the entry refreshes only when the live
//       value actually changes, so secret rotation and tests that setenv
//       keep working (a frozen `static const` would break rotation and
//       `auth_service_test.cpp`'s re-sign case). One tiny mutex guards the
//       map; the hot paths (login/upgrade) never allocate on a hit.
struct CachedVar {
    bool have = false;
    bool set = false;
    std::string value;
};

std::mutex& EnvCacheMutex() {
    static std::mutex mu;
    return mu;
}

std::unordered_map<std::string, CachedVar>& EnvCache() {
    static std::unordered_map<std::string, CachedVar> cache;
    return cache;
}

const std::string& CachedEnv(const char* key, const char* fallback) {
    const char* live = std::getenv(key);  // outside the lock; no allocation
    const bool live_set = live != nullptr;
    std::lock_guard<std::mutex> lock(EnvCacheMutex());
    CachedVar& slot = EnvCache()[key];
    if (!slot.have || slot.set != live_set ||
        (live_set && slot.value != live)) {
        slot.have = true;
        slot.set = live_set;
        slot.value = live_set ? live : fallback;
    }
    return slot.value;
}

// INFO: `Env::Require` semantics (throw when unset) over the cached value.
const std::string& CachedEnvRequire(const char* key) {
    const char* live = std::getenv(key);
    if (live == nullptr) {
        // Match Env::Require's message so callers see the same error.
        throw std::runtime_error(std::string("[Env] Required variable '") +
                                 key + "' is not set");
    }
    return CachedEnv(key, "");
}

struct TokenVersionCache {
    struct Entry {
        int version = 0;
        int user_id = 0;
    };
    std::mutex mu;
    std::unordered_map<std::string, Entry> versions;
    std::uint64_t hits = 0;
};

TokenVersionCache& GetTokenVersionCache() {
    static TokenVersionCache cache;
    return cache;
}

/** Trims surrounding whitespace and lowercases an email for storage/lookup. */
std::string NormaliseEmail(std::string email) {
    const auto first = email.find_first_not_of(" \t\r\n");
    const auto last = email.find_last_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    email = email.substr(first, last - first + 1);
    std::transform(email.begin(), email.end(), email.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    return email;
}

/**
 * True when `email` has a plausible shape: one `@`, a non-empty local part, a
 * domain with a dot, and no whitespace or control characters. Control
 * characters matter beyond hygiene: SQLite binds with a length, but the
 * throttle keys on the raw string, so a NUL let one address dodge a lockout
 * while still matching the stored account.
 */
bool IsEmailShaped(const std::string& email) {
    if (email.size() < 3 || email.size() > 254) return false;
    for (const unsigned char c : email) {
        if (c <= 0x20 || c == 0x7f) return false;
    }
    const auto at = email.find('@');
    if (at == std::string::npos || at == 0 || at + 1 >= email.size()) return false;
    if (email.find('@', at + 1) != std::string::npos) return false;
    const std::string domain = email.substr(at + 1);
    const auto dot = domain.find('.');
    if (dot == std::string::npos || dot == 0 || dot + 1 >= domain.size()) return false;
    return domain.back() != '.';
}

constexpr char kAllowedUsername[] =
    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_";

constexpr std::string_view kPlaceholderEmailSuffix = "@beta.invalid";

bool IsUsernameShaped(const std::string& username) {
    return username.size() >= contract::kUsernameMin &&
           username.size() <= contract::kUsernameMax &&
           username.find_first_not_of(kAllowedUsername) == std::string::npos;
}

}  // namespace

AuthService::AuthService(Database& db)
    : db_(db),
      login_throttle_(std::stoi(Env::Get("LOGIN_MAX_FAILS", "5")),
                      std::chrono::seconds(std::stoi(Env::Get("LOGIN_LOCKOUT_SEC", "300")))),
      last_evict_(LoginThrottle::Clock::now()) {}

VoidResult AuthService::Register(const std::string& username, const std::string& email,
                                  const std::string& password, const std::string& locale) {
    if (username.size() < contract::kUsernameMin || username.size() > contract::kUsernameMax) {
        return std::unexpected(Error::InvalidInput("Username must be 3–32 characters"));
    }

    // INFO: Charset allowlist matches the frontend's registration rule. Anything
    //       else (spaces, control chars, ANSI escapes) would be stored and later
    //       written into logs/labels.
    if (username.find_first_not_of(kAllowedUsername) != std::string::npos) {
        return std::unexpected(Error::InvalidInput(
            "Username can only contain letters, numbers, and underscores"));
    }

    if (password.size() < static_cast<size_t>(contract::kPasswordMin)) {
        return std::unexpected(Error::InvalidInput("Password must be at least 8 characters"));
    }

    std::string lower_username = username;
    std::transform(lower_username.begin(), lower_username.end(), lower_username.begin(),
                   [](unsigned char c){ return std::tolower(c); });

    const bool open_signup = Env::Flag("UNI_BETA");
    std::string normalised_email;
    if (open_signup) {
        normalised_email = lower_username + std::string(kPlaceholderEmailSuffix);
    } else {
        if (email.empty()) {
            return std::unexpected(Error::InvalidInput("Email is required"));
        }
        normalised_email = NormaliseEmail(email);
        if (!IsEmailShaped(normalised_email)) {
            return std::unexpected(Error::InvalidInput("Enter a valid email address"));
        }
    }

    auto duplicate = db_.QueryOne(
        "SELECT id FROM users WHERE lower(username) = lower(?) OR lower(email) = ?;",
        {username, normalised_email});

    if (!duplicate) {
        Logger::Error("[Auth] DB error during register: " + duplicate.error().message);
        return std::unexpected(Error::DatabaseFail(duplicate.error().message));
    }

    bool is_reserved = lower_username.starts_with("bot_");

    if (!is_reserved) {
        for (const auto& bot_name : match::kReservedBotNames) {
            std::string lower_bot = bot_name;
            std::transform(lower_bot.begin(), lower_bot.end(), lower_bot.begin(),
                           [](unsigned char c){ return std::tolower(c); });

            if (lower_username == lower_bot) {
                is_reserved = true;
                break;
            }
        }
    }

    if (is_reserved) {
        return std::unexpected(Error::InvalidInput("This username is reserved for AI bots"));
    }

    if (duplicate->has_value()) {
        return std::unexpected(Error::Conflict("Username or email already taken"));
    }

    auto hashed = HashPassword(password);
    if (!hashed) return std::unexpected(hashed.error());

    // INFO: The stored string is "<base64_salt>:<base64_hash>". It is split
    //       here so the DB schema keeps salt and hash in separate columns.
    auto colon = hashed->find(':');
    std::string salt_b64 = hashed->substr(0, colon);
    std::string hash_b64 = hashed->substr(colon + 1);

    int created_at = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());

    auto result = db_.Exec(
        "INSERT INTO users (username, pass_hash, salt, email, created_at, locale, "
        "email_verified) VALUES (?, ?, ?, ?, ?, ?, ?);",
        {username, hash_b64, salt_b64, normalised_email, created_at, locale,
         open_signup ? 1 : 0});

    if (!result) {
        Logger::Error("[Auth] DB insert failed: " + result.error().message);
        return std::unexpected(Error::DatabaseFail(result.error().message));
    }

    Logger::Info("[Auth] Registered user: " + username);
    return {};
}

Result<AuthSession> AuthService::Login(const std::string& email, const std::string& password,
                                        const std::string& client_ip) {
    // INFO: Bound the throttle map: sweep idle entries at most once a minute.
    const auto now = LoginThrottle::Clock::now();
    if (now - last_evict_ >= std::chrono::seconds(60)) {
        last_evict_ = now;
        login_throttle_.Evict();
    }

    // INFO: Per-(email,ip) lockout, checked before any DB lookup or PBKDF2 so
    //       a locked-out attacker costs nothing. Per-IP keying avoids letting
    //       a third party lock a victim out by spamming their email.
    std::string normalised_email = NormaliseEmail(email);
    const bool open_signup = Env::Flag("UNI_BETA");
    if (open_signup && normalised_email.ends_with(kPlaceholderEmailSuffix)) {
        // INFO: The placeholder address is the same account as the username.
        //       One throttle key keeps the guess budget from doubling.
        normalised_email.resize(normalised_email.size() - kPlaceholderEmailSuffix.size());
    }
    const bool by_username = open_signup && normalised_email.find('@') == std::string::npos;
    if (by_username ? !IsUsernameShaped(normalised_email) : !IsEmailShaped(normalised_email)) {
        // INFO: Same answer as a wrong password: a malformed identifier is not
        //       worth a separate code, and it must not reach the DB.
        return std::unexpected(Error::Unauthorised("Invalid credentials"));
    }
    const std::string throttle_key = normalised_email + "|" + client_ip;
    if (login_throttle_.IsLocked(throttle_key)) {
        return std::unexpected(Error::TooManyRequests(
            "Too many failed attempts. Try again later."));
    }

    const char* lookup_sql = by_username
        ? "SELECT id, username, pass_hash, salt, token_version FROM users "
          "WHERE lower(username) = ?;"
        : "SELECT id, username, pass_hash, salt, token_version FROM users "
          "WHERE lower(email) = ?;";
    auto row_result = db_.QueryOne(lookup_sql, {normalised_email});

    if (!row_result) {
        Logger::Error("[Auth] DB error during login: " + row_result.error().message);
        return std::unexpected(Error::DatabaseFail(row_result.error().message));
    }

    if (!row_result->has_value()) {
        // INFO: Spend the same PBKDF2 cost as a real account so response time
        //       does not disclose whether the email exists. Constant, valid-
        //       shaped salt:hash (all-zero base64), never compared for equality.
        static constexpr char kDummyStored[] =
            "AAAAAAAAAAAAAAAAAAAAAA==:"
            "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=";
        (void)VerifyPassword(password, kDummyStored);
        login_throttle_.RecordFailure(throttle_key);
        return std::unexpected(Error::Unauthorised("Invalid credentials"));
    }

    const DbRow& row       = row_result->value();
    std::string  username  = row.Get<std::string>("username");
    std::string  hash_b64  = row.Get<std::string>("pass_hash");
    std::string  salt_b64  = row.Get<std::string>("salt");
    const int    token_version = row.GetOr<int>("token_version", 0);
    const int    user_id       = row.GetOr<int>("id", 0);

    // INFO: Reconstruct the "<salt>:<hash>" format that VerifyPassword expects.
    std::string stored = salt_b64 + ":" + hash_b64;

    if (!VerifyPassword(password, stored)) {
        login_throttle_.RecordFailure(throttle_key);
        return std::unexpected(Error::Unauthorised("Invalid credentials"));
    }

    login_throttle_.Reset(throttle_key);

    // INFO: token_version and id rode along in the initial SELECT, so sign
    // (saves IssueToken's second DB hop on every login).
    auto token = IssueTokenWithVersion(username, token_version, user_id, false);
    if (!token) return std::unexpected(token.error());

    Logger::Info("[Auth] Login successful: " + username);
    return AuthSession{username, *token};
}

Result<AuthSession> AuthService::CreateGuestSession() {
    auto username = GenerateGuestName();
    if (!username) return std::unexpected(username.error());

    auto token = IssueToken(*username);
    if (!token) return std::unexpected(token.error());

    Logger::Info("[Auth] Guest session issued: " + *username);
    return AuthSession{*username, *token};
}

Result<AccountStatus> AuthService::GetAccountStatus(const std::string& username) {
    auto row_result = db_.QueryOne(
        "SELECT id, email, email_verified, locale FROM users WHERE username = ?;",
        {username});

    if (!row_result) {
        Logger::Error("[Auth] DB error in GetAccountStatus: " + row_result.error().message);
        return std::unexpected(Error::DatabaseFail(row_result.error().message));
    }

    if (!row_result->has_value()) {
        return std::unexpected(Error::NotFound("User not found"));
    }

    const DbRow& row = row_result->value();
    return AccountStatus{
        row.Get<int>("id"),
        row.Get<std::string>("email"),
        static_cast<bool>(row.Get<int>("email_verified")),
        row.Get<std::string>("locale")
    };
}

bool AuthService::IsFullMember(const std::string& username) {
    // Runs on the DB worker thread; the loop thread blocks on the future.
    auto row_result = Database::Get().QueryOneAsync(
        "SELECT email_verified FROM users WHERE username = ?;",
        {username}).get();

    if (!row_result || !row_result->has_value()) {
        return false;
    }

    return row_result->value().Get<int>("email_verified") == 1;
}

Result<std::string> AuthService::GenerateGuestName() {
    // INFO: 5 random base32 chars ≈ 33M names, enough entropy that two
    //       concurrent guests won't collide at this project's scale.
    static constexpr char kNameAlphabet[] = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";
    static constexpr int  kNameLen        = 5;

    unsigned char raw[kNameLen];
    if (RAND_bytes(raw, kNameLen) != 1) {
        return std::unexpected(Error::Internal("[Auth] CSPRNG failure: RAND_bytes returned 0"));
    }

    std::string username = "Guest#";
    for (int i = 0; i < kNameLen; ++i) {
        username += kNameAlphabet[raw[i] % (sizeof(kNameAlphabet) - 1)];
    }
    return username;
}

// INFO: PBKDF2 is battle-tested and acceptable for this project scale. The
//       hashing itself runs on the CryptoPool (see common/crypto_pool.hpp):
//       these methods only enqueue and block on the future, so the loop
//       thread never sits through the ~200k iterations. Request latency is
//       unchanged; HTTP handlers still see a synchronous call.
Result<std::string> AuthService::HashPassword(const std::string& password) {
    return CryptoPool::Get().HashPasswordAsync(password).get();
}

bool AuthService::VerifyPassword(const std::string& password, const std::string& stored) {
    return CryptoPool::Get().VerifyPasswordAsync(password, stored).get();
}

// JWT, issue + verify
//
// INFO: jwt-cpp uses a fluent builder API. A JWT is created with:
//         - algorithm  : HS256 (HMAC-SHA256), symmetric, using JWT_SECRET
//         - subject    : username (who this token represents)
//         - issued_at  : current UTC time (for audit / debugging)
//         - expires_at : now + 24 hours (after which the token is rejected)

//       The secret is fetched via a refresh-on-change cache over
//       Env::Require (see CachedEnvRequire above) so that secret rotation
//       (SIGHUP + Env::Load) works without restart. In a hot path you'd
//       freeze it, but token issuance / verification happen only at login
//       and upgrade, not per-message; the cache still avoids the per-call
//       getenv + heap allocation on the steady state.
Result<std::string> AuthService::IssueToken(const std::string& username) {
    // INFO: Guests have no row; their tokens carry ver=0, uid=0 and the guest
    //       flag, and are never revoked. Runs on the DB worker thread; the
    //       loop thread blocks on the future.
    int version = 0;
    int user_id = 0;
    auto row = Database::Get().QueryOneAsync(
        "SELECT id, token_version FROM users WHERE username = ?;", {username}).get();
    if (!row) return std::unexpected(row.error());
    if (row->has_value()) {
        version = row->value().Get<int>("token_version");
        user_id = row->value().Get<int>("id");
    }
    return IssueTokenWithVersion(username, version, user_id, !row->has_value());
}

Result<std::string> AuthService::IssueTokenWithVersion(const std::string& username,
                                                        int version, int user_id,
                                                        bool guest) {
    using namespace std::chrono;

    std::string secret;
    try {
        secret = CachedEnvRequire("JWT_SECRET");
    } catch (const std::exception& e) {
        return std::unexpected(Error::Internal(e.what()));
    }

    auto now    = system_clock::now();
    auto expiry = now + hours(24);

    // INFO: jwt::create() returns a builder; each method returns *this for
    //       chaining. sign() finalises the builder and returns the encoded
    //       token string.
    return jwt::create<jwt::traits::nlohmann_json>()
        .set_type("JWT")
        .set_subject(username)
        .set_issued_at(now)
        .set_expires_at(expiry)
        .set_payload_claim("ver", jwt::claim(std::to_string(version)))
        .set_payload_claim("uid", jwt::claim(std::to_string(user_id)))
        .set_payload_claim("guest", jwt::claim(guest))
        .sign(jwt::algorithm::hs256{secret});
}

Result<JwtPayload> AuthService::VerifyToken(const std::string& token) {
    std::string secret;
    try {
        secret = CachedEnvRequire("JWT_SECRET");
    } catch (const std::exception& e) {
        return std::unexpected(Error::Internal(e.what()));
    }

    try {
        // INFO: jwt::verify() builds a verifier; verify(decoded) does the
        //       actual check. It throws jwt::token_verification_exception (or
        //       subclasses) on failure.
        auto verifier = jwt::verify<jwt::traits::nlohmann_json>()
            .allow_algorithm(jwt::algorithm::hs256{secret})
            // INFO: with_type("JWT") rejects tokens with a different typ header
            .with_type("JWT");

        // INFO: jwt::decode() parses the three dot-separated base64url
        //       segments. This step throws if the token is structurally
        //       malformed.
        auto decoded = jwt::decode<jwt::traits::nlohmann_json>(token);

        // INFO: This throws if signature is invalid, token is expired, etc.
        verifier.verify(decoded);

        // INFO: jwt-cpp validates `exp` only when the token carries one, so a
        //       correctly signed token with no expiry would never expire.
        if (!decoded.has_payload_claim("exp")) {
            return std::unexpected(Error::Unauthorised("Session expired"));
        }

        // INFO: Revocation check. A missing "ver" (legacy token) is treated as
        //       version 0; a user who has since reset their password is at a
        //       higher version and the token is rejected.
        int claim_version = 0;
        if (decoded.has_payload_claim("ver")) {
            try {
                claim_version = std::stoi(decoded.get_payload_claim("ver").as_string());
            } catch (...) {
                claim_version = -1;  // malformed claim never matches a stored version >= 0
            }
        }

        // INFO: A guest token carries no account, so it needs no row and no
        //       version. It still has to prove its guest flag, which stops a
        //       member token from ever being downgraded into a rowless one.
        const bool claim_guest = decoded.has_payload_claim("guest") &&
                                 decoded.get_payload_claim("guest").as_boolean();
        if (claim_guest) {
            JwtPayload payload;
            payload.username = decoded.get_subject();
            return payload;
        }

        // INFO: Every member token must name the immutable account id. A name
        //       alone survives deletion and re-registration, which would hand
        //       the old session to whoever registers the name next.
        if (!decoded.has_payload_claim("uid")) {
            return std::unexpected(Error::Unauthorised("Session revoked"));
        }
        int claim_uid = -1;
        try {
            claim_uid = std::stoi(decoded.get_payload_claim("uid").as_string());
        } catch (...) {
            return std::unexpected(Error::Unauthorised("Session revoked"));
        }

        int stored_version = -1;
        int stored_uid = -1;
        bool cache_hit = false;
        {
            auto& c = GetTokenVersionCache();
            std::lock_guard<std::mutex> lock(c.mu);
            auto it = c.versions.find(decoded.get_subject());
            if (it != c.versions.end()) {
                stored_version = it->second.version;
                stored_uid = it->second.user_id;
                cache_hit = true;
                c.hits++;
            }
        }

        if (!cache_hit) {
            // Runs on the DB worker thread; the loop thread blocks on the future.
            auto row = Database::Get().QueryOneAsync(
                "SELECT id, token_version FROM users WHERE username = ?;",
                {decoded.get_subject()}).get();
            if (!row) return std::unexpected(row.error());
            if (!row->has_value()) {
                // INFO: The account is gone. Its token dies with it.
                return std::unexpected(Error::Unauthorised("Session revoked"));
            }
            stored_version = row->value().Get<int>("token_version");
            stored_uid = row->value().Get<int>("id");
            auto& c = GetTokenVersionCache();
            std::lock_guard<std::mutex> lock(c.mu);
            c.versions[decoded.get_subject()] = {stored_version, stored_uid};
        }

        if (claim_uid != stored_uid) {
            return std::unexpected(Error::Unauthorised("Session revoked"));
        }
        if (stored_version != claim_version) {
            return std::unexpected(Error::Unauthorised("Session revoked"));
        }

        JwtPayload payload;
        // INFO: get_subject() returns the "sub" claim as std::string.
        payload.username = decoded.get_subject();
        return payload;
    } catch (const std::exception& e) {
        // INFO: Collapse all jwt-cpp exceptions into the Error type so
        //       callers don't need to know about jwt-cpp internals.
        return std::unexpected(Error::Unauthorised(
            std::string("JWT verification failed: ") + e.what()));
    }
}

VoidResult AuthService::RevokeAllSessions(const std::string& username) {
    auto res = Database::Get().Exec(
        "UPDATE users SET token_version = token_version + 1 WHERE username = ?;", {username});
    if (!res) return std::unexpected(res.error());
    InvalidateTokenVersion(username);
    return {};
}

void AuthService::InvalidateTokenVersion(const std::string& username) {
    auto& c = GetTokenVersionCache();
    std::lock_guard<std::mutex> lock(c.mu);
    c.versions.erase(username);
}

void AuthService::ClearTokenVersionCacheForTests() {
    ClearTokenVersionCache();
    auto& c = GetTokenVersionCache();
    std::lock_guard<std::mutex> lock(c.mu);
    c.hits = 0;
}

void AuthService::ClearTokenVersionCache() {
    auto& c = GetTokenVersionCache();
    std::lock_guard<std::mutex> lock(c.mu);
    c.versions.clear();
}

std::uint64_t AuthService::TokenVersionCacheHitsForTests() {
    auto& c = GetTokenVersionCache();
    std::lock_guard<std::mutex> lock(c.mu);
    return c.hits;
}

bool AuthService::GetPrivacyMode(const std::string& username) {
    auto row_result = Database::Get().QueryOne(
        "SELECT privacy_mode FROM users WHERE username = ?;", {username});
    if (!row_result || !row_result->has_value()) return false;
    return row_result->value().Get<int>("privacy_mode") == 1;
}

VoidResult AuthService::SetPrivacyMode(const std::string& username,
                                       bool enabled) {
    auto res = Database::Get().Exec(
        "UPDATE users SET privacy_mode = ? WHERE username = ?;",
        {enabled ? 1 : 0, username});
    if (!res) return std::unexpected(res.error());
    return {};
}
