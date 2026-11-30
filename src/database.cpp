#include "database.hpp"

void DbRow::Set(const std::string& col, DbValue val) {
    data_[col] = std::move(val);
}

bool DbRow::Has(const std::string& col) const {
    return data_.contains(col);
}

namespace {

struct Migration {
    int         version;
    const char* sql;
};

static constexpr Migration MIGRATIONS[] = {
    { 1, R"sql(
        CREATE TABLE IF NOT EXISTS users (
            id        INTEGER PRIMARY KEY AUTOINCREMENT,
            username  TEXT    NOT NULL UNIQUE,
            pass_hash TEXT    NOT NULL,
            salt      TEXT    NOT NULL,
            email     TEXT    NOT NULL UNIQUE
        );
        CREATE TABLE IF NOT EXISTS matches (
            id               INTEGER PRIMARY KEY AUTOINCREMENT,
            winner_username  TEXT    NOT NULL,
            ended_at         DATETIME DEFAULT CURRENT_TIMESTAMP
        );
        CREATE TABLE IF NOT EXISTS match_participants (
            match_id INTEGER NOT NULL,
            username TEXT    NOT NULL,
            FOREIGN KEY(match_id) REFERENCES matches(id) ON DELETE CASCADE,
            PRIMARY KEY(match_id, username)
        );
        CREATE TABLE IF NOT EXISTS player_stats (
            username          TEXT PRIMARY KEY,
            total_wins        INTEGER DEFAULT 0,
            total_losses      INTEGER DEFAULT 0,
            cards_played_red     INTEGER DEFAULT 0,
            cards_played_blue    INTEGER DEFAULT 0,
            cards_played_green   INTEGER DEFAULT 0,
            cards_played_yellow  INTEGER DEFAULT 0,
            cards_played_0    INTEGER DEFAULT 0,
            cards_played_1    INTEGER DEFAULT 0,
            cards_played_2    INTEGER DEFAULT 0,
            cards_played_3    INTEGER DEFAULT 0,
            cards_played_4    INTEGER DEFAULT 0,
            cards_played_5    INTEGER DEFAULT 0,
            cards_played_6    INTEGER DEFAULT 0,
            cards_played_7    INTEGER DEFAULT 0,
            cards_played_8    INTEGER DEFAULT 0,
            cards_played_9    INTEGER DEFAULT 0,
            cards_played_skip        INTEGER DEFAULT 0,
            cards_played_reverse     INTEGER DEFAULT 0,
            cards_played_draw2       INTEGER DEFAULT 0,
            cards_played_draw4       INTEGER DEFAULT 0,
            cards_played_colorswitch INTEGER DEFAULT 0
        );
        CREATE TABLE IF NOT EXISTS saved_matches (
            id         TEXT PRIMARY KEY,
            state_json TEXT     NOT NULL,
            saved_at   DATETIME DEFAULT CURRENT_TIMESTAMP,
            expires_at DATETIME DEFAULT (datetime('now', '+1 day'))
        );
        CREATE TABLE IF NOT EXISTS saved_match_participants (
            match_id TEXT NOT NULL,
            username TEXT NOT NULL,
            FOREIGN KEY(match_id) REFERENCES saved_matches(id) ON DELETE CASCADE,
            PRIMARY KEY(match_id, username)
        );
    )sql" },
    { 2, "ALTER TABLE player_stats RENAME COLUMN cards_played_colorswitch TO cards_played_jolly;" },
    { 3, R"sql(
        CREATE TABLE IF NOT EXISTS friends (
            user_a     TEXT     NOT NULL,
            user_b     TEXT     NOT NULL,
            status     TEXT     NOT NULL DEFAULT 'pending',
            created_at DATETIME DEFAULT CURRENT_TIMESTAMP,
            PRIMARY KEY(user_a, user_b)
        );
    )sql" },
    { 4, R"sql(
        CREATE TABLE IF NOT EXISTS chat_dms (
            id         INTEGER PRIMARY KEY AUTOINCREMENT,
            sender     TEXT     NOT NULL,
            recipient  TEXT     NOT NULL,
            nonce      TEXT     NOT NULL,
            ciphertext TEXT     NOT NULL,
            created_at DATETIME DEFAULT CURRENT_TIMESTAMP
        );
        CREATE INDEX IF NOT EXISTS idx_chat_dms_pair
            ON chat_dms(sender, recipient, id);
    )sql" },
    { 5, R"sql(
        CREATE TABLE IF NOT EXISTS match_history (
            match_id     TEXT     NOT NULL,
            username     TEXT     NOT NULL,
            mode         TEXT     NOT NULL,
            placement    INTEGER,
            result       TEXT     NOT NULL,
            ended_reason TEXT     NOT NULL,
            ranked       INTEGER  NOT NULL,
            ended_at     DATETIME DEFAULT CURRENT_TIMESTAMP
        );
        CREATE INDEX IF NOT EXISTS idx_match_history_user
            ON match_history(username, ended_at);
        CREATE INDEX IF NOT EXISTS idx_match_history_match
            ON match_history(match_id);
    )sql" },
    // Migration v6: Email verification schema
    // (a) ADD COLUMN defaults must be constant, hence DEFAULT 0/text constant + explicit UPDATE
    // (b) Verification timestamps are unix-seconds INTEGER, unlike v1-v4's DATETIME text columns
    // (c) user_id as email_verification_codes PRIMARY KEY enforces one-active-code-per-user
    { 6, R"sql(
        ALTER TABLE users ADD COLUMN email_verified INTEGER NOT NULL DEFAULT 0;
        ALTER TABLE users ADD COLUMN created_at     INTEGER NOT NULL DEFAULT 0;
        ALTER TABLE users ADD COLUMN locale         TEXT    NOT NULL DEFAULT 'en';
        UPDATE users SET email_verified = 0;
        CREATE TABLE IF NOT EXISTS email_verification_codes (
            user_id       INTEGER PRIMARY KEY REFERENCES users(id) ON DELETE CASCADE,
            code_hash     TEXT    NOT NULL,
            expires_at    INTEGER NOT NULL,
            attempt_count INTEGER NOT NULL DEFAULT 0,
            created_at    INTEGER NOT NULL
        );
        CREATE TABLE IF NOT EXISTS email_send_log (
            id        INTEGER PRIMARY KEY AUTOINCREMENT,
            user_id   INTEGER NOT NULL,
            sent_at   INTEGER NOT NULL
        );
        CREATE INDEX IF NOT EXISTS idx_email_send_log_user
            ON email_send_log(user_id, sent_at);
    )sql" },
    // Migration v7: password reset (magic link) schema.
    // (a) user_id as PRIMARY KEY enforces one-active-token-per-user, mirroring
    //     email_verification_codes.
    // (b) token_hash is SHA-256 hex, so a DB read never yields a usable token;
    //     the unique index makes token->user lookup a point query.
    // (c) ON DELETE CASCADE plus the reaper's explicit cleanup covers account
    //     removal even if the foreign_keys pragma is off.
    { 7, R"sql(
        CREATE TABLE IF NOT EXISTS password_reset_tokens (
            user_id    INTEGER PRIMARY KEY REFERENCES users(id) ON DELETE CASCADE,
            token_hash TEXT    NOT NULL,
            expires_at INTEGER NOT NULL,
            created_at INTEGER NOT NULL
        );
        CREATE UNIQUE INDEX IF NOT EXISTS idx_password_reset_tokens_hash
            ON password_reset_tokens(token_hash);
    )sql" },
    // Migration v8: per-user token version for JWT revocation. IssueToken embeds
    // the current value as a "ver" claim; VerifyToken rejects a token whose
    // claim no longer matches (bumped on password reset and logout).
    { 8, "ALTER TABLE users ADD COLUMN token_version INTEGER NOT NULL DEFAULT 0;" },
    // Migration v9: DM rows gain an AAD-version marker. Version 1 binds the
    // ciphertext to (sender, recipient); legacy rows stay 0 and decrypt without
    // AAD.
    { 9, "ALTER TABLE chat_dms ADD COLUMN aad_version INTEGER NOT NULL DEFAULT 0;" },
    // Migration v10: drop orphaned player_stats aggregates. Bots and guests
    // never have a `users` row (auth reserves bot names; guests are DB-less), so
    // any aggregate without a matching account is stale bot/legacy data. The
    // leaderboard ranks only registered accounts, so these rows are unreachable
    // anyway — this removes them from storage too.
    { 10, "DELETE FROM player_stats WHERE username NOT IN (SELECT username FROM users);" },
    // Migration v11: per-user Streamer/Privacy Mode. 0 shows the hidden cards
    // of the seat to spectators; 1 shows card backs. Guests have no row and
    // keep the setting for the socket session only.
    { 11, "ALTER TABLE users "
          "ADD COLUMN privacy_mode INTEGER NOT NULL DEFAULT 0;" },
    // Migration v12: leaderboard read path. The top-50 DENSE_RANK query
    // sorts the whole player_stats table on every miss; this covering index
    // keeps the sort cheap as accounts grow. IF NOT EXISTS: safe on fresh
    // DBs (v1 CREATE TABLE has no index) and on upgrades.
    { 12, "CREATE INDEX IF NOT EXISTS idx_player_stats_rank "
          "ON player_stats(total_wins DESC, total_losses ASC);" },
    // Migration v13: per-account avatar loadout. JSON text; NULL means "never
    // saved, use the catalogue default". One active loadout per account in 0.7.
    { 13, "ALTER TABLE users ADD COLUMN avatar_loadout TEXT;" },
    // Migration v14: cash ledger and item ownership. The ledger is append-only;
    // `users.cash_balance` is the cached sum and changes only alongside a ledger
    // row. UNIQUE(user_id, source, ref) makes every earn/spend idempotent, and
    // the ownership primary key makes a grant or purchase once per item.
    { 14, R"sql(
        CREATE TABLE IF NOT EXISTS cash_ledger (
            id         INTEGER PRIMARY KEY AUTOINCREMENT,
            user_id    INTEGER NOT NULL REFERENCES users(id),
            amount     INTEGER NOT NULL,
            source     TEXT    NOT NULL,
            ref        TEXT    NOT NULL,
            created_at INTEGER NOT NULL,
            UNIQUE(user_id, source, ref)
        );
        CREATE TABLE IF NOT EXISTS item_ownership (
            user_id     INTEGER NOT NULL REFERENCES users(id),
            item_id     TEXT    NOT NULL,
            source      TEXT    NOT NULL,
            acquired_at INTEGER NOT NULL,
            PRIMARY KEY(user_id, item_id)
        );
        ALTER TABLE users ADD COLUMN cash_balance INTEGER NOT NULL DEFAULT 0;
    )sql" },
    // Migration v15: shop backend. `wishlist` is private per-user membership;
    // `user_cosmetics` keeps one equipped cosmetic per slot. The ownership
    // index serves the "most bought in the last N days" ranking.
    { 15, R"sql(
        CREATE TABLE IF NOT EXISTS wishlist (
            user_id INTEGER NOT NULL REFERENCES users(id),
            item_id TEXT NOT NULL,
            created_at INTEGER NOT NULL,
            PRIMARY KEY(user_id, item_id)
        );
        CREATE TABLE IF NOT EXISTS user_cosmetics (
            user_id INTEGER NOT NULL REFERENCES users(id),
            slot TEXT NOT NULL,
            item_id TEXT NOT NULL,
            updated_at INTEGER NOT NULL,
            PRIMARY KEY(user_id, slot)
        );
        CREATE INDEX IF NOT EXISTS idx_item_ownership_purchased
            ON item_ownership(source, acquired_at, item_id);
    )sql" },
    // Migration v16: Workshop registry. Metadata only; the encrypted bundle
    // bytes live in the object store. Visibility and entitlement are checked
    // server-side at staging time.
    { 16, R"sql(
        CREATE TABLE IF NOT EXISTS workshop_mods (
            mod_id               TEXT PRIMARY KEY,
            owner_user_id        INTEGER NOT NULL,
            origin               TEXT NOT NULL,
            visibility           TEXT NOT NULL,
            status               TEXT NOT NULL,
            version              TEXT NOT NULL,
            bundle_hash          TEXT NOT NULL,
            bundle_bytes         INTEGER NOT NULL,
            storage_key          TEXT NOT NULL,
            created_s            INTEGER NOT NULL,
            updated_s            INTEGER NOT NULL,
            published_s          INTEGER NOT NULL DEFAULT 0,
            entitlement_required INTEGER NOT NULL DEFAULT 0
        );
        CREATE TABLE IF NOT EXISTS workshop_versions (
            mod_id       TEXT NOT NULL,
            version      TEXT NOT NULL,
            bundle_hash  TEXT NOT NULL,
            bundle_bytes INTEGER NOT NULL,
            storage_key  TEXT NOT NULL,
            created_s    INTEGER NOT NULL,
            PRIMARY KEY (mod_id, version)
        );
        CREATE TABLE IF NOT EXISTS workshop_access (
            mod_id    TEXT NOT NULL,
            user_id   INTEGER NOT NULL,
            granted_s INTEGER NOT NULL,
            PRIMARY KEY (mod_id, user_id)
        );
        CREATE TABLE IF NOT EXISTS workshop_entitlements (
            user_id    INTEGER NOT NULL,
            mod_id     TEXT NOT NULL,
            source     TEXT NOT NULL,
            ref        TEXT NOT NULL,
            granted_s  INTEGER NOT NULL,
            PRIMARY KEY (user_id, mod_id),
            UNIQUE (source, ref)
        );
        CREATE INDEX IF NOT EXISTS idx_workshop_mods_owner
            ON workshop_mods(owner_user_id);
        CREATE INDEX IF NOT EXISTS idx_workshop_mods_visibility
            ON workshop_mods(visibility, status);
    )sql" },
    // Migration v17: Workshop upload idempotency. One row per (user, request)
    // so a retried upload returns the stored result and writes no second
    // object.
    { 17, R"sql(
        CREATE TABLE IF NOT EXISTS workshop_uploads (
            user_id     INTEGER NOT NULL,
            request_id  TEXT    NOT NULL,
            mod_id      TEXT    NOT NULL,
            version     TEXT    NOT NULL,
            bundle_hash TEXT    NOT NULL,
            created_s   INTEGER NOT NULL,
            PRIMARY KEY (user_id, request_id)
        );
    )sql" },
    // Migration v18: player decks. A deck is a reference (`base_deck`) plus the
    // required mods and JSON overrides, never a frozen snapshot. `share_code`
    // is a bearer secret for view and copy only. `user_deck_slots` carries the
    // unlock receipt (`last_price`, `last_request_id`) until the economy ledger
    // owns the charge; the request id makes a retried unlock a no-op.
    { 18, R"sql(
        CREATE TABLE IF NOT EXISTS user_decks (
            deck_id        INTEGER PRIMARY KEY AUTOINCREMENT,
            owner_user_id  INTEGER NOT NULL,
            name           TEXT    NOT NULL,
            description    TEXT    NOT NULL DEFAULT '',
            visibility     TEXT    NOT NULL,
            base_deck      TEXT    NOT NULL,
            mods           TEXT    NOT NULL,
            overrides      TEXT    NOT NULL,
            copy_of        INTEGER,
            share_code     TEXT,
            created_s      INTEGER NOT NULL,
            updated_s      INTEGER NOT NULL
        );
        CREATE UNIQUE INDEX IF NOT EXISTS idx_user_decks_share
            ON user_decks(share_code) WHERE share_code IS NOT NULL;
        CREATE INDEX IF NOT EXISTS idx_user_decks_owner
            ON user_decks(owner_user_id);
        CREATE INDEX IF NOT EXISTS idx_user_decks_visibility
            ON user_decks(visibility);
        CREATE TABLE IF NOT EXISTS user_deck_slots (
            user_id         INTEGER PRIMARY KEY,
            slots           INTEGER NOT NULL DEFAULT 3,
            last_price      INTEGER NOT NULL DEFAULT 0,
            last_request_id TEXT
        );
    )sql" },
    // Migration v19: `user_deck_slots` keeps the owner and the slot count. The
    // unlock receipt columns never gained a reader or a writer; the ledger row
    // (`source = 'deck_slot'`, `ref = request_id`) records the charge and the
    // retry, so the two columns are dead weight.
    { 19, "ALTER TABLE user_deck_slots DROP COLUMN last_price;"
          "ALTER TABLE user_deck_slots DROP COLUMN last_request_id;" },
    // Migration v20: Workshop identity. Row metadata that names a mod to
    // players. `name` stays NULL until a bundle default or the boot backfill
    // writes it, so NULL marks a row that still needs identity. The author is
    // the uploading account; the bundle author string is only `credits`.
    { 20, R"sql(
        ALTER TABLE workshop_mods ADD COLUMN name TEXT;
        ALTER TABLE workshop_mods ADD COLUMN summary TEXT;
        ALTER TABLE workshop_mods ADD COLUMN description_md TEXT;
        ALTER TABLE workshop_mods ADD COLUMN author_user_id INTEGER;
        ALTER TABLE workshop_mods ADD COLUMN credits TEXT;
        ALTER TABLE workshop_mods ADD COLUMN capsule_hash TEXT;
        ALTER TABLE workshop_mods ADD COLUMN gallery_hashes TEXT NOT NULL DEFAULT '[]';
        ALTER TABLE workshop_mods ADD COLUMN tags TEXT NOT NULL DEFAULT '[]';
        ALTER TABLE workshop_mods ADD COLUMN needs_identity INTEGER NOT NULL DEFAULT 0;
        UPDATE workshop_mods SET author_user_id = owner_user_id;
    )sql" },
    // Migration v21: Workshop moderation audit. One row per operator action,
    // written in the same transaction as the status change. `actor_user_id` is
    // the operator account (0 = system, the internal token route; operators
    // are above 0, so it cannot collide); `reason` is the operator's text and
    // is never bundle content. Rows are kept forever, never purged, and the
    // table has no foreign key on purpose: a row outlives a deleted mod or
    // user, which is what an audit needs.
    { 21, R"sql(
        CREATE TABLE IF NOT EXISTS workshop_audit (
            id            INTEGER PRIMARY KEY AUTOINCREMENT,
            at_s          INTEGER NOT NULL,
            actor_user_id INTEGER NOT NULL,
            action        TEXT    NOT NULL,
            mod_id        TEXT    NOT NULL,
            version       TEXT    NOT NULL,
            reason        TEXT    NOT NULL DEFAULT ''
        );
        CREATE INDEX IF NOT EXISTS idx_workshop_audit_mod
            ON workshop_audit(mod_id, at_s);
    )sql" },
    // Migration v22: the last approved version. A new upload of a public mod
    // returns the row to `draft` while the approved copy stays live, so the row
    // keeps the version, bundle size and identity players must see until the
    // review swaps them. Every column is NULL until the first approval.
    { 22, R"sql(
        ALTER TABLE workshop_mods ADD COLUMN published_version TEXT;
        ALTER TABLE workshop_mods ADD COLUMN published_bundle_hash TEXT;
        ALTER TABLE workshop_mods ADD COLUMN published_bundle_bytes INTEGER;
        ALTER TABLE workshop_mods ADD COLUMN published_name TEXT;
        ALTER TABLE workshop_mods ADD COLUMN published_summary TEXT;
        ALTER TABLE workshop_mods ADD COLUMN published_description_md TEXT;
        ALTER TABLE workshop_mods ADD COLUMN published_credits TEXT;
        ALTER TABLE workshop_mods ADD COLUMN published_capsule_hash TEXT;
        ALTER TABLE workshop_mods ADD COLUMN published_gallery_hashes TEXT NOT NULL DEFAULT '[]';
        ALTER TABLE workshop_mods ADD COLUMN published_needs_identity INTEGER NOT NULL DEFAULT 0;
        UPDATE workshop_mods SET
            published_version = version,
            published_bundle_hash = bundle_hash,
            published_bundle_bytes = bundle_bytes,
            published_name = name,
            published_summary = summary,
            published_description_md = description_md,
            published_credits = credits,
            published_capsule_hash = capsule_hash,
            published_gallery_hashes = gallery_hashes,
            published_needs_identity = needs_identity
        WHERE status = 'published';
    )sql" },
    // Migration v23: the Players number counts the entitlement rows of one
    // mod, so the count subquery needs an index on `mod_id` rather than a
    // scan of the whole table per listed row.
    { 23, R"sql(
        CREATE INDEX IF NOT EXISTS idx_workshop_entitlements_mod
            ON workshop_entitlements(mod_id);
    )sql" },
    // Migration v24: username prefix search for `GET /users/lookup`.
    // INFO: v21-v23 are claimed in landing order by their own branches:
    //       feat/workshop-moderation-api (workshop_audit),
    //       fix/workshop-published-version (published_version) and
    //       feat/workshop-acquire-free (entitlements index), so this entry
    //       takes the next number after them.
    // The UNIQUE `username` index is BINARY, so a case-insensitive range or LIKE
    // cannot use it; this NOCASE copy turns the lookup into a covering seek that
    // reads no column other than `username`.
    { 24, "CREATE INDEX IF NOT EXISTS idx_users_username_nocase "
          "ON users(username COLLATE NOCASE);" },
    // Migration v25: the Workshop `popular` sort counts the entitlements that a
    // mod gained inside a time range. A range seek on (granted_s, mod_id) reads
    // only the rows in the range and no table page, so the cost follows the
    // number of recent grants, not the size of the table.
    { 25, "CREATE INDEX IF NOT EXISTS idx_workshop_entitlements_granted "
          "ON workshop_entitlements(granted_s, mod_id);" },
};

}  // namespace

// Database implementation

Database::Database()  = default;
Database::~Database() { Close(); }

Database::TxnHold::TxnHold(Database& db) : db_(db) {
    // INFO: a nested transaction on the holding thread keeps the outer lock,
    //       so only the outermost hold takes and releases it.
    if (db_.TxnLockHeldByThisThread()) return;
    db_.db_mutex_.lock();
    db_.in_txn_.store(std::this_thread::get_id(), std::memory_order_relaxed);
    owned_ = true;
}

Database::TxnHold::~TxnHold() {
    if (!owned_) return;
    db_.in_txn_.store(std::thread::id{}, std::memory_order_relaxed);
    db_.db_mutex_.unlock();
}

bool Database::TxnLockHeldByThisThread() const {
    return in_txn_.load(std::memory_order_relaxed) == std::this_thread::get_id();
}

std::unique_lock<std::recursive_mutex> Database::LockForStatement() {
    std::unique_lock<std::recursive_mutex> lock(db_mutex_, std::defer_lock);
    if (!TxnLockHeldByThisThread()) lock.lock();
    return lock;
}

bool Database::OnWorkerThread() const {
    return worker_.IsWorkerThread();
}

Database& Database::Get() {
    static Database instance;
    return instance;
}

VoidResult Database::Open(std::string_view path) {
    std::lock_guard<std::recursive_mutex> lock(db_mutex_);
    if (sqlite3_open(path.data(), &db_) != SQLITE_OK) {
        return std::unexpected(Error::DatabaseFail(sqlite3_errmsg(db_)));
    }

    // INFO: WAL lets a backup reader take a consistent snapshot while the
    //       server keeps writing; the default rollback journal can tear a
    //       concurrent file copy. synchronous=NORMAL is the safe pairing
    //       with WAL, and busy_timeout avoids spurious SQLITE_BUSY when the
    //       backup reader and the server briefly overlap.
    const char* pragmas =
        "PRAGMA journal_mode=WAL;"
        "PRAGMA synchronous=NORMAL;"
        "PRAGMA busy_timeout=5000;";
    char* err = nullptr;
    if (sqlite3_exec(db_, pragmas, nullptr, nullptr, &err) != SQLITE_OK) {
        std::string msg = err ? err : "Unknown error";
        sqlite3_free(err);
        return std::unexpected(Error::DatabaseFail(msg));
    }
    return {};
}

void Database::Close() {
    std::lock_guard<std::recursive_mutex> lock(db_mutex_);
    ClearStmtCache();
    if (db_) {
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

bool Database::IsOpen() const {
    std::lock_guard<std::recursive_mutex> lock(db_mutex_);
    return db_ != nullptr;
}

VoidResult Database::ApplySchemaDirect(const char* sql) {
    auto lock = LockForStatement();
    if (!db_) return std::unexpected(Error::DatabaseFail("Database is not open"));
    char* zErrMsg = nullptr;
    // INFO: sqlite3_exec runs everything in the string until the end
    int rc = sqlite3_exec(db_, sql, nullptr, nullptr, &zErrMsg);

    if (rc != SQLITE_OK) {
        std::string err = zErrMsg ? zErrMsg : "Unknown error";
        sqlite3_free(zErrMsg);  // Must free this!
        return std::unexpected(Error::DatabaseFail(err));
    }
    // sqlite3_exec runs raw DDL outside the cache; any schema change may have
    // invalidated cached stmts, so drop them (migrations are rare — cheap).
    ClearStmtCache();
    return {};
}

VoidResult Database::ApplySchema(const char* sql) {
    if (OnWorkerThread()) return ApplySchemaDirect(sql);
    std::string owned = sql ? sql : "";
    return worker_.Enqueue([this, owned]() -> VoidResult {
        return ApplySchemaDirect(owned.c_str());
    }, "apply_schema").get();
}

namespace {

// Binds params to an already-prepared stmt. Uses SQLITE_STATIC for text:
// every caller steps (and resets) before its Direct method returns, while
// `params` lives in the worker-task closure above it on the stack, so the
// pointed-to strings always outlive the step.
void BindParams(sqlite3_stmt* stmt, const std::vector<DbValue>& params) {
    for (size_t i = 0; i < params.size(); ++i) {
        int index = static_cast<int>(i) + 1;  // SQLite uses 1-based indexing for params

        // INFO: C++23 std::visit handles the variant types safely
        std::visit([&](auto&& arg) {
            using T = std::decay_t<decltype(arg)>;
            if constexpr (std::is_same_v<T, int>) {
                sqlite3_bind_int(stmt, index, arg);
            } else if constexpr (std::is_same_v<T, double>) {
                sqlite3_bind_double(stmt, index, arg);
            } else if constexpr (std::is_same_v<T, std::string>) {
                sqlite3_bind_text(stmt, index, arg.c_str(), -1, SQLITE_STATIC);
            } else if constexpr (std::is_same_v<T, std::nullptr_t>) {
                sqlite3_bind_null(stmt, index);
            }
        }, params[i]);
    }
}

}  // namespace

sqlite3_stmt* Database::Prepare(const char* sql, const std::vector<DbValue>& params) {
    // Worker-thread-only cache: every caller is a *Direct method and all of
    // those run on the single DbWorker thread, so no locking is needed here
    // beyond db_mutex_, which callers already hold.
    if (!sql) return nullptr;
    statements_run_.fetch_add(1, std::memory_order_relaxed);
    auto it = stmt_cache_.find(sql);
    if (it != stmt_cache_.end()) {
        sqlite3_reset(it->second);
        sqlite3_clear_bindings(it->second);
        stmt_cache_hits_.fetch_add(1, std::memory_order_relaxed);
        BindParams(it->second, params);
        return it->second;
    }
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return nullptr;
    }
    stmt_cache_.emplace(sql, stmt);
    BindParams(stmt, params);
    return stmt;
}

sqlite3_stmt* Database::ReprepareAfterSchemaChange(const char* sql,
                                                   const std::vector<DbValue>& params) {
    std::string key(sql ? sql : "");
    auto it = stmt_cache_.find(key);
    if (it != stmt_cache_.end()) {
        sqlite3_finalize(it->second);
        stmt_cache_.erase(it);
    }
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        return nullptr;
    }
    stmt_cache_.emplace(std::move(key), stmt);
    BindParams(stmt, params);
    return stmt;
}

void Database::ClearStmtCache() {
    for (auto& [sql, stmt] : stmt_cache_) sqlite3_finalize(stmt);
    stmt_cache_.clear();
}

std::uint64_t Database::StatementsRunForTests() const {
    return statements_run_.load(std::memory_order_relaxed);
}

void Database::FailNextCommitForTests() {
    commit_failures_armed_.store(1, std::memory_order_relaxed);
}

bool Database::TakeCommitFailureForTests() {
    return commit_failures_armed_.exchange(0, std::memory_order_relaxed) != 0;
}

std::uint64_t Database::StmtCacheHitsForTests() const {
    return stmt_cache_hits_.load(std::memory_order_relaxed);
}

DbRow Database::ReadRow(sqlite3_stmt* stmt) {
    DbRow row;
    int col_count = sqlite3_column_count(stmt);

    for (int i = 0; i < col_count; ++i) {
        std::string col_name = sqlite3_column_name(stmt, i);
        int type = sqlite3_column_type(stmt, i);

        if (type == SQLITE_INTEGER) {
            row.Set(col_name, sqlite3_column_int(stmt, i));
        } else if (type == SQLITE_FLOAT) {
            row.Set(col_name, sqlite3_column_double(stmt, i));
        } else if (type == SQLITE_TEXT) {
            const unsigned char* text = sqlite3_column_text(stmt, i);
            // INFO: Null guard for text columns
            row.Set(col_name,
                   text ? std::string(reinterpret_cast<const char*>(text)) : DbValue(nullptr));
        } else {
            row.Set(col_name, nullptr);
        }
    }
    return row;
}


VoidResult Database::ExecDirect(const char* sql, const std::vector<DbValue>& params) {
    auto lock = LockForStatement();
    if (!db_) return std::unexpected(Error::DatabaseFail("Database is not open"));
    sqlite3_stmt* stmt = Prepare(sql, params);
    if (!stmt) return std::unexpected(Error::DatabaseFail(sqlite3_errmsg(db_)));

    int rc = sqlite3_step(stmt);
    if (rc == SQLITE_SCHEMA) {
        // DDL executed through another cached stmt invalidated this one.
        stmt = ReprepareAfterSchemaChange(sql, params);
        if (!stmt) return std::unexpected(Error::DatabaseFail(sqlite3_errmsg(db_)));
        rc = sqlite3_step(stmt);
    }
    sqlite3_reset(stmt);

    if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
        return std::unexpected(Error::DatabaseFail(sqlite3_errmsg(db_)));
    }
    return {};
}

VoidResult Database::Exec(const char* sql, std::vector<DbValue> params) {
    if (OnWorkerThread()) return ExecDirect(sql, params);
    std::string owned = sql ? sql : "";
    return worker_.Enqueue([this, owned, params = std::move(params)]() mutable -> VoidResult {
        return ExecDirect(owned.c_str(), params);
    }, "exec").get();
}

std::future<VoidResult> Database::ExecAsync(std::string sql, std::vector<DbValue> params) {
    if (OnWorkerThread()) {
        // Called from inside a worker task (e.g. nested in RunInTxn): run
        // inline and return a ready future — enqueue + block here would
        // deadlock on our own queue.
        std::promise<VoidResult> p;
        p.set_value(ExecDirect(sql.c_str(), params));
        return p.get_future();
    }
    return worker_.Enqueue([this, sql = std::move(sql),
                            params = std::move(params)]() mutable -> VoidResult {
        return ExecDirect(sql.c_str(), params);
    }, "exec");
}

Result<std::vector<DbRow>> Database::QueryDirect(const char* sql,
                                                const std::vector<DbValue>& params) {
    auto lock = LockForStatement();
    if (!db_) return std::unexpected(Error::DatabaseFail("Database is not open"));
    sqlite3_stmt* stmt = Prepare(sql, params);
    if (!stmt) return std::unexpected(Error::DatabaseFail(sqlite3_errmsg(db_)));

    int rc = sqlite3_step(stmt);
    if (rc == SQLITE_SCHEMA) {
        stmt = ReprepareAfterSchemaChange(sql, params);
        if (!stmt) return std::unexpected(Error::DatabaseFail(sqlite3_errmsg(db_)));
        rc = sqlite3_step(stmt);
    }
    std::vector<DbRow> rows;
    while (rc == SQLITE_ROW) {
        rows.push_back(ReadRow(stmt));
        rc = sqlite3_step(stmt);
    }

    sqlite3_reset(stmt);
    return rows;
}

Result<std::vector<DbRow>> Database::Query(const char* sql, std::vector<DbValue> params) {
    if (OnWorkerThread()) return QueryDirect(sql, params);
    std::string owned = sql ? sql : "";
    return worker_.Enqueue([this, owned, params = std::move(params)]() mutable
                           -> Result<std::vector<DbRow>> {
        return QueryDirect(owned.c_str(), params);
    }, "query").get();
}

std::future<Result<std::vector<DbRow>>> Database::QueryAsync(std::string sql,
                                                             std::vector<DbValue> params) {
    if (OnWorkerThread()) {
        std::promise<Result<std::vector<DbRow>>> p;
        p.set_value(QueryDirect(sql.c_str(), params));
        return p.get_future();
    }
    return worker_.Enqueue([this, sql = std::move(sql),
                            params = std::move(params)]() mutable
                           -> Result<std::vector<DbRow>> {
        return QueryDirect(sql.c_str(), params);
    }, "query");
}

Result<std::optional<DbRow>> Database::QueryOneDirect(const char* sql,
                                                     const std::vector<DbValue>& params) {
    auto lock = LockForStatement();
    if (!db_) return std::unexpected(Error::DatabaseFail("Database is not open"));
    sqlite3_stmt* stmt = Prepare(sql, params);
    if (!stmt) return std::unexpected(Error::DatabaseFail(sqlite3_errmsg(db_)));

    int rc = sqlite3_step(stmt);
    if (rc == SQLITE_SCHEMA) {
        stmt = ReprepareAfterSchemaChange(sql, params);
        if (!stmt) return std::unexpected(Error::DatabaseFail(sqlite3_errmsg(db_)));
        rc = sqlite3_step(stmt);
    }
    if (rc == SQLITE_ROW) {
        DbRow row = ReadRow(stmt);
        sqlite3_reset(stmt);
        return row;
    }

    sqlite3_reset(stmt);
    // INFO: a step error is a failed read, never "no such row": the stage
    //       budget treats an absent row as an orphan it may delete.
    if (rc != SQLITE_DONE) {
        return std::unexpected(Error::DatabaseFail(sqlite3_errmsg(db_)));
    }
    return std::nullopt;
}

Result<std::optional<DbRow>> Database::QueryOne(const char* sql, std::vector<DbValue> params) {
    if (OnWorkerThread()) return QueryOneDirect(sql, params);
    // INFO: a point read takes db_mutex_ without waiting for the worker queue
    //       when the mutex is free, so a token lookup on the request thread
    //       skips the handoff instead of paying ~9 us for it. A busy DB still
    //       queues, so the request thread never waits longer than the query
    //       already in flight. An open transaction holds the mutex for its
    //       whole life, so this read queues behind it and sees only committed
    //       rows.
    if (db_mutex_.try_lock()) {
        std::lock_guard<std::recursive_mutex> held(db_mutex_, std::adopt_lock);
        return QueryOneDirect(sql, params);
    }
    std::string owned = sql ? sql : "";
    return worker_.Enqueue([this, owned, params = std::move(params)]() mutable
                           -> Result<std::optional<DbRow>> {
        return QueryOneDirect(owned.c_str(), params);
    }, "query_one").get();
}

std::future<Result<std::optional<DbRow>>> Database::QueryOneAsync(std::string sql,
                                                                  std::vector<DbValue> params) {
    if (OnWorkerThread()) {
        std::promise<Result<std::optional<DbRow>>> p;
        p.set_value(QueryOneDirect(sql.c_str(), params));
        return p.get_future();
    }
    return worker_.Enqueue([this, sql = std::move(sql),
                            params = std::move(params)]() mutable
                           -> Result<std::optional<DbRow>> {
        return QueryOneDirect(sql.c_str(), params);
    }, "query_one");
}

int Database::GetSchemaVersion() {
    auto result = QueryOne("PRAGMA user_version;", {});
    if (!result || !result.value()) return 0;
    return result.value()->Get<int>("user_version");
}

VoidResult Database::SetSchemaVersion(int version) {
    return ApplySchema(("PRAGMA user_version = " + std::to_string(version) + ";").c_str());
}

VoidResult Database::RunMigrations() {
    int current = GetSchemaVersion();
    for (const auto& m : MIGRATIONS) {
        if (m.version <= current) continue;
        TransactionGuard tx(*this);
        if (!tx.Ok()) {
            return std::unexpected(tx.GetError());
        }
        if (auto r = ApplySchema(m.sql); !r) {
            return r;
        }
        if (auto r = SetSchemaVersion(m.version); !r) {
            return r;
        }
        if (auto r = tx.Commit(); !r) {
            return r;
        }
        Logger::Info("[DB] Migration v", m.version, " applied");
    }
    return {};
}
