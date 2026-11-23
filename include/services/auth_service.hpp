#pragma once
#include <chrono>
#include <cstdint>
#include <string>
#include <result.hpp>
#include <database.hpp>
#include <common/login_throttle.hpp>

/**
 * @file auth_service.hpp
 * @brief Domain layer for authentication: password hashing, JWT issuance and
 * verification, login throttling, guest identity, and account registration.
 */

/**
 * @struct JwtPayload
 * @brief Represents the data (payload) extracted from a successfully verified JWT token.
 */
struct JwtPayload {
    /**< The identifying name of the authenticated user (the token's 'sub' field). */
    std::string username;
};

/**
 * @struct AuthSession
 * @brief A freshly-established session: the identity it belongs to and its
 * signed token.
 */
struct AuthSession {
    std::string username;
    std::string token;
};

struct AccountStatus {
    int id;
    std::string email;
    bool email_verified;
    std::string locale;
};

/**
 * @class AuthService
 * @brief Owns the authentication domain logic, independent of the HTTP/wire
 * layer: password hashing (PBKDF2-HMAC-SHA256 with a per-user salt and a
 * global pepper), HS256 JWT issuance/verification, per-(email,ip) login
 * throttling, guest identity generation, and account registration.
 */
class AuthService {
public:
    /**
     * @param db Database to read/write user accounts against.
     */
    explicit AuthService(Database& db = Database::Get());

    /**
     * @brief Validates and registers a new account.
     * @param username Desired username (length-checked, rejected if reserved
     * for AI bots).
     * @param email Account email. Required: the column is NOT NULL UNIQUE and it is the address verification codes are sent to.
     * @param password Plaintext password (length-checked, then hashed).
     * @return VoidResult Empty on success, or the reason registration was
     * rejected/failed.
     */
    VoidResult Register(const std::string& username, const std::string& email,
                         const std::string& password, const std::string& locale = "en");

    /**
     * @brief Verifies credentials against the throttle and the stored hash,
     * issuing a session token on success.
     * @param email Account email to look up.
     * @param password Plaintext password to verify.
     * @param client_ip Resolved client IP, used as part of the throttle key.
     * @return Result<AuthSession> The issued session, or the reason login
     * was rejected (invalid credentials, throttled, DB/internal failure).
     */
    Result<AuthSession> Login(const std::string& email, const std::string& password,
                               const std::string& client_ip);

    /**
     * @brief Issues an ephemeral, account-less guest session with a freshly
     * generated display name.
     * @return Result<AuthSession> The guest session, or an error if name/token
     * generation failed.
     */
    Result<AuthSession> CreateGuestSession();

    /**
     * @brief Gets account status for a given username.
     * @param username The account username to look up.
     * @return Result<AccountStatus> The account status, or Error::NotFound if no such user.
     */
    Result<AccountStatus> GetAccountStatus(const std::string& username);

    /**
     * @brief Generates a cryptographic salt and computes the hash of the password.
     * @param password The plaintext password entered by the user.
     * @return Result<std::string> Composite format stored in the DB:
     * `<base64_salt>:<base64_hash>`, or an error if the CSPRNG/PBKDF2 failed.
     */
    static Result<std::string> HashPassword(const std::string& password);

    /**
     * @brief Checks whether a plaintext password matches the one stored in the DB.
     * @param password The plaintext password entered at login.
     * @param stored The string from the DB in the format `<salt>:<hash>`.
     * @return true if the credentials match, false otherwise.
     */
    static bool VerifyPassword(const std::string& password, const std::string& stored);

    /**
     * @brief Generates a new signed JWT token.
     * @param username The username to insert into the payload (the 'sub' field).
     * @return Result<std::string> The complete token string, or an error if
     * the signing secret could not be read.
     */
    static Result<std::string> IssueToken(const std::string& username);

    /**
     * @brief Signs a JWT with an already-known account identity (no DB hop).
     * Login fetches `id` and `token_version` in its initial user lookup, so it
     * signs directly instead of paying IssueToken's second SELECT.
     *
     * The token carries the immutable account id (`uid`) and a guest flag. A
     * username alone is not enough: after a row is deleted the name can be
     * registered again, and a token bound to the name would inherit the new
     * account.
     */
    static Result<std::string> IssueTokenWithVersion(const std::string& username,
                                                      int version, int user_id,
                                                      bool guest);

    /**
     * @brief Verifies a JWT token and extracts its payload. Called by
     * `WebServer` at the beginning of every WebSocket upgrade attempt.
     * @param token The raw JWT string.
     * @return Result<JwtPayload> The extracted payload on success, or an Error.
     */
    static Result<JwtPayload> VerifyToken(const std::string& token);

    /**
     * @brief Generates a random guest display name ("Guest#" + 5 base32
     * characters). The '#' falls outside the registration username pattern,
     * so a guest can never collide with a registered account.
     * @return Result<std::string> The generated name, or an error if the
     * CSPRNG failed.
     */
    static Result<std::string> GenerateGuestName();

    /**
     * @brief Checks if a user is fully registered and email-verified.
     * @param username The username to check.
     * @return true if the user exists and has email_verified == 1, false otherwise (e.g. guests, unverified).
     */
    static bool IsFullMember(const std::string& username);

    /**
     * @brief Invalidates every outstanding JWT for this account by bumping the
     * stored token version. Affects all devices (sessions are otherwise
     * stateless); a no-op for guests, who have no row.
     */
    static VoidResult RevokeAllSessions(const std::string& username);

    /**
     * @brief Drops the cached token version for an account so the next
     * verification reads the current value from the database.
     *
     * Every path that bumps `token_version` outside RevokeAllSessions must call
     * this, or the cache keeps honouring the old version and the bump is
     * invisible to verification.
     */
    static void InvalidateTokenVersion(const std::string& username);

    /**
     * @brief Reads the Streamer/Privacy Mode of an account.
     * @return true when the account has the mode on; false when it is off, or
     * for a guest, who has no row.
     */
    static bool GetPrivacyMode(const std::string& username);

    /**
     * @brief Saves the Streamer/Privacy Mode of an account. A no-op for
     * guests, who have no row.
     */
    static VoidResult SetPrivacyMode(const std::string& username, bool enabled);

    static void ClearTokenVersionCacheForTests();

    /**
     * @brief Drops every cached token version. Verification then re-reads the
     * database per account, so a deleted account cannot keep a cached version
     * that still matches its token. Used after a bulk delete.
     */
    static void ClearTokenVersionCache();
    static std::uint64_t TokenVersionCacheHitsForTests();

private:
    Database& db_;
    LoginThrottle login_throttle_;
    LoginThrottle::Clock::time_point last_evict_;
};
