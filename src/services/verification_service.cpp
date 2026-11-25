#include <services/verification_service.hpp>
#include <common/crypto_hash.hpp>
#include <common/email_send_log.hpp>
#include <logger.hpp>
#include <openssl/rand.h>
#include <openssl/crypto.h>
#include <chrono>
#include <cstdint>
#include <format>

VerificationService::VerificationService(Database& db) : db_(db) {}

namespace {
int NowSeconds() {
    return static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}
}  // namespace

Result<std::string> VerificationService::GenerateCode() {
    // INFO: Rejection sampling avoids modulo bias: values >= 4'294'000'000u
    //       are redrawn so that the remaining range divides evenly into
    //       1'000'000 buckets (each digit combination equally likely).
    static constexpr uint32_t kRejectionCeiling = 4'294'000'000u;

    uint32_t value;
    do {
        unsigned char raw[4];
        if (RAND_bytes(raw, sizeof(raw)) != 1) {
            return std::unexpected(
                Error::Internal("[Verify] CSPRNG failure: RAND_bytes returned 0"));
        }
        value = (static_cast<uint32_t>(raw[0]) << 24) |
                (static_cast<uint32_t>(raw[1]) << 16) |
                (static_cast<uint32_t>(raw[2]) << 8)  |
                (static_cast<uint32_t>(raw[3]));
    } while (value >= kRejectionCeiling);

    uint32_t code = value % 1'000'000u;
    return std::format("{:06}", code);
}

std::string VerificationService::HashCode(const std::string& code) {
    // INFO: Delegates to the shared SHA-256 helper so verification codes and
    //       password-reset tokens cannot drift apart.
    return Sha256Hex(code);
}

namespace {
// Shared by IssueCode/IssueCodeForEmail: given the looked-up user row,
// generates+hashes a fresh code and upserts it as the user's sole active
// verification code.
Result<IssuedCode> IssueCodeForUser(Database& db, const DbRow& row) {
    int user_id = row.Get<int>("id");

    if (row.Get<int>("email_verified") == 1) {
        return std::unexpected(Error::Conflict("Already verified"));
    }

    auto code = VerificationService::GenerateCode();
    if (!code) return std::unexpected(code.error());

    std::string hash = VerificationService::HashCode(*code);
    int now        = NowSeconds();
    int expires_at = now + VerificationService::kExpirySeconds;

    auto fut = db.RunInTxn(
        [user_id, hash, expires_at, now, email = row.Get<std::string>("email"),
         username = row.Get<std::string>("username"),
         locale = row.Get<std::string>("locale"), code = *code](Database& d) -> Result<IssuedCode> {
            auto insert = d.Exec(
                "INSERT OR REPLACE INTO email_verification_codes "
                "(user_id, code_hash, expires_at, attempt_count, created_at) "
                "VALUES (?, ?, ?, 0, ?);",
                {user_id, hash, expires_at, now});
            if (!insert) return std::unexpected(insert.error());

            Logger::Info("[Verify] code issued user_id=" + std::to_string(user_id));

            return IssuedCode{
                user_id,
                email,
                username,
                locale,
                code,
            };
        });
    return fut.get();
}
}  // namespace

Result<IssuedCode> VerificationService::IssueCode(const std::string& username) {
    auto row_result = db_.QueryOne(
        "SELECT id, email, username, locale, email_verified FROM users WHERE username = ?;",
        {username});
    if (!row_result) return std::unexpected(row_result.error());
    if (!row_result->has_value()) {
        return std::unexpected(Error::NotFound("User not found"));
    }
    return IssueCodeForUser(db_, row_result->value());
}

Result<IssuedCode> VerificationService::IssueCodeForEmail(const std::string& email) {
    auto row_result = db_.QueryOne(
        "SELECT id, email, username, locale, email_verified FROM users WHERE email = ?;",
        {email});
    if (!row_result) return std::unexpected(row_result.error());
    if (!row_result->has_value()) {
        return std::unexpected(Error::NotFound("User not found"));
    }
    return IssueCodeForUser(db_, row_result->value());
}

namespace {
// Shared by every rejected ConfirmCode branch: the write that ends the attempt
// is already committed by the time the caller sees the error, so the error and
// its log reason travel back as a value and are returned after COMMIT.
struct ConfirmOutcome {
    std::optional<Error> error;
    const char* reason = "";
};
}  // namespace

VoidResult VerificationService::ConfirmCode(int user_id, const std::string& submitted) {
    // INFO: The read (attempt_count/expires_at), the cap/expiry branch, and
    //       the resulting write (increment/delete/confirm) all happen inside
    //       one RunInTxn closure, which runs BEGIN..COMMIT wholly on the single
    //       DB worker, so the whole check-then-act sequence is atomic. Without
    //       this, N concurrent guesses could all read the same pre-increment
    //       attempt_count before any of their increments committed, letting
    //       more than kMaxAttempts guesses land before the cap trips.
    auto outcome = db_.RunInTxn([&](Database& db) -> Result<ConfirmOutcome> {
        auto row_result = db.QueryOne(
            "SELECT code_hash, expires_at, attempt_count FROM email_verification_codes "
            "WHERE user_id = ?;",
            {user_id});
        if (!row_result) return std::unexpected(row_result.error());

        if (!row_result->has_value()) {
            return ConfirmOutcome{Error::Unauthorised("Invalid or expired code"), "wrong"};
        }

        const DbRow& row = row_result->value();
        int attempt_count = row.Get<int>("attempt_count");

        if (attempt_count >= kMaxAttempts) {
            auto del = db.Exec("DELETE FROM email_verification_codes WHERE user_id = ?;",
                               {user_id});
            if (!del) return std::unexpected(del.error());
            return ConfirmOutcome{
                Error::TooManyRequests("Too many attempts. Request a new code."), "locked"};
        }

        int expires_at = row.Get<int>("expires_at");
        if (NowSeconds() >= expires_at) {
            auto del = db.Exec("DELETE FROM email_verification_codes WHERE user_id = ?;",
                               {user_id});
            if (!del) return std::unexpected(del.error());
            return ConfirmOutcome{Error::Unauthorised("Invalid or expired code"), "expired"};
        }

        std::string stored_hash    = row.Get<std::string>("code_hash");
        std::string submitted_hash = HashCode(submitted);

        bool match = stored_hash.size() == submitted_hash.size() &&
                     stored_hash.size() == 64 &&
                     CRYPTO_memcmp(stored_hash.data(), submitted_hash.data(),
                                   stored_hash.size()) == 0;

        if (!match) {
            auto update = db.Exec(
                "UPDATE email_verification_codes SET attempt_count = attempt_count + 1 "
                "WHERE user_id = ?;",
                {user_id});
            if (!update) return std::unexpected(update.error());
            return ConfirmOutcome{Error::Unauthorised("Invalid or expired code"), "wrong"};
        }

        auto update_user = db.Exec("UPDATE users SET email_verified = 1 WHERE id = ?;", {user_id});
        if (!update_user) return std::unexpected(update_user.error());

        auto delete_code = db.Exec("DELETE FROM email_verification_codes WHERE user_id = ?;",
                                   {user_id});
        if (!delete_code) return std::unexpected(delete_code.error());

        return ConfirmOutcome{};
    }).get();

    if (!outcome) return std::unexpected(outcome.error());
    if (!outcome->error.has_value()) return {};
    Logger::Info("[Verify] confirm failed user_id=" + std::to_string(user_id) +
                 " reason=" + std::string(outcome->reason));
    return std::unexpected(*outcome->error);
}

Result<int> VerificationService::SendsInLast24h(int user_id) {
    return EmailSendLog(db_).SendsInLast24h(user_id);
}

void VerificationService::RecordSend(int user_id) {
    EmailSendLog(db_).RecordSend(user_id);
}
