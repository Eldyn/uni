#include <decks/deck_store.hpp>

#include <match/cardschema/model.hpp>
#include <match/modload/mod_loader.hpp>

#include <algorithm>
#include <cctype>
#include <ctime>
#include <random>
#include <set>
#include <utility>

namespace uni::decks {

namespace {

/** @brief The share-code alphabet: no 0/O, no 1/I/L (design D11). */
constexpr char kShareAlphabet[] = "23456789ABCDEFGHJKMNPQRSTUVWXYZ";
constexpr std::size_t kShareCodeLength = 8;
constexpr int kShareMintAttempts = 8;
constexpr int kMaxListLimit = 100;

bool IsControl(unsigned char c) { return c < 0x20 || c == 0x7F; }

/** @brief Drops control characters; UTF-8 continuation bytes are all >= 0x80. */
std::string StripControl(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        if (!IsControl(static_cast<unsigned char>(c))) out.push_back(c);
    }
    return out;
}

std::string TrimSpaces(const std::string& text) {
    std::size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin]))) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1]))) --end;
    return text.substr(begin, end - begin);
}

/** @brief Counts UTF-8 code points, so a name limit counts characters, not bytes. */
std::size_t CodePointCount(const std::string& text) {
    std::size_t count = 0;
    for (const char c : text) {
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++count;
    }
    return count;
}

int NowSeconds() { return static_cast<int>(std::time(nullptr)); }

DbValue NullValue() { return DbValue(std::nullptr_t{}); }

nlohmann::json ParseJsonObject(const std::string& text) {
    nlohmann::json parsed = nlohmann::json::parse(text, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) parsed = nlohmann::json::object();
    return parsed;
}

std::vector<std::string> ParseStringArray(const std::string& text) {
    std::vector<std::string> out;
    nlohmann::json parsed = nlohmann::json::parse(text, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_array()) return out;
    for (const nlohmann::json& item : parsed) {
        if (item.is_string()) out.push_back(item.get<std::string>());
    }
    return out;
}

nlohmann::json NormalizedOverrides(const std::string& text) {
    nlohmann::json overrides = ParseJsonObject(text);
    if (!overrides.contains("cards") || !overrides["cards"].is_object()) {
        overrides["cards"] = nlohmann::json::object();
    }
    if (!overrides.contains("settings") || !overrides["settings"].is_object()) {
        overrides["settings"] = nlohmann::json::object();
    }
    return overrides;
}

DeckRow DeckRowFromDb(const DbRow& row) {
    DeckRow deck;
    deck.id            = row.Get<int>("deck_id");
    deck.owner_user_id = row.Get<int>("owner_user_id");
    deck.name          = row.GetOr<std::string>("name", "");
    deck.description   = row.GetOr<std::string>("description", "");
    deck.visibility    = row.GetOr<std::string>("visibility", "private");
    deck.base_deck     = row.GetOr<std::string>("base_deck", "");
    deck.mods          = ParseStringArray(row.GetOr<std::string>("mods", "[]"));
    deck.overrides     = NormalizedOverrides(row.GetOr<std::string>("overrides", "{}"));
    const int copy_of  = row.GetOr<int>("copy_of", 0);
    if (copy_of > 0) deck.copy_of = copy_of;
    const std::string code = row.GetOr<std::string>("share_code", "");
    if (!code.empty()) deck.share_code = code;
    deck.created_s = row.GetOr<int>("created_s", 0);
    deck.updated_s = row.GetOr<int>("updated_s", 0);
    deck.owner_username = row.GetOr<std::string>("owner_username", "");
    return deck;
}

std::string ModsJson(const std::vector<std::string>& mods) {
    return nlohmann::json(mods).dump();
}

std::string GenerateShareCode() {
    std::random_device seed_source;
    static thread_local std::mt19937_64 rng(seed_source());
    std::uniform_int_distribution<std::size_t> pick(0, sizeof(kShareAlphabet) - 2);
    std::string code(kShareCodeLength, kShareAlphabet[0]);
    for (char& c : code) c = kShareAlphabet[pick(rng)];
    return code;
}

/** @brief Validates and canonicalises the editable fields of `input`. */
VoidResult NormalizeDeck(const DeckRow& input, DeckRow& out) {
    out = input;

    out.name        = TrimSpaces(StripControl(input.name));
    out.description = TrimSpaces(StripControl(input.description));
    if (out.name.empty()) {
        return std::unexpected(Error::InvalidInput("deck name must not be empty"));
    }
    if (CodePointCount(out.name) > static_cast<std::size_t>(kMaxDeckNameLength)) {
        return std::unexpected(Error::InvalidInput("deck name is longer than 64 characters"));
    }
    if (CodePointCount(out.description) > static_cast<std::size_t>(kMaxDeckDescriptionLength)) {
        return std::unexpected(
            Error::InvalidInput("deck description is longer than 500 characters"));
    }
    if (!IsValidDeckVisibility(out.visibility)) {
        return std::unexpected(Error::InvalidInput("deck visibility must be private, friends "
                                                   "or public"));
    }
    if (!match::modload::IsValidKindId(out.base_deck)) {
        return std::unexpected(Error::InvalidInput("base_deck must be a namespace:id deck id"));
    }

    std::set<std::string> mods;
    for (const std::string& id : input.mods) {
        if (!match::modload::IsValidLocalId(id)) {
            return std::unexpected(Error::InvalidInput("mod id '" + id + "' is not valid"));
        }
        mods.insert(id);
    }
    if (mods.empty()) {
        return std::unexpected(Error::InvalidInput("a deck must name at least one mod"));
    }
    out.mods.assign(mods.begin(), mods.end());

    if (!input.overrides.is_object()) {
        return std::unexpected(Error::InvalidInput("overrides must be a JSON object"));
    }
    nlohmann::json cards    = nlohmann::json::object();
    nlohmann::json settings = nlohmann::json::object();
    for (auto entry = input.overrides.begin(); entry != input.overrides.end(); ++entry) {
        const std::string& key = entry.key();
        if (key == "cards") {
            if (!entry.value().is_object()) {
                return std::unexpected(Error::InvalidInput("overrides.cards must be an object"));
            }
            for (auto card = entry.value().begin(); card != entry.value().end(); ++card) {
                if (card.key().empty() || !card.value().is_number_integer()) {
                    return std::unexpected(Error::InvalidInput(
                        "overrides.cards values must be integers"));
                }
                const int count = card.value().get<int>();
                if (count < 0 || count > match::cardschema::kMaximumDeckCards) {
                    return std::unexpected(Error::InvalidInput(
                        "card count for '" + card.key() + "' is out of range"));
                }
                cards[card.key()] = count;
            }
        } else if (key == "settings") {
            if (!entry.value().is_object()) {
                return std::unexpected(Error::InvalidInput("overrides.settings must be an object"));
            }
            for (auto setting = entry.value().begin(); setting != entry.value().end(); ++setting) {
                if (setting.key().empty() || !setting.value().is_number_integer()) {
                    return std::unexpected(Error::InvalidInput(
                        "overrides.settings values must be integers"));
                }
                settings[setting.key()] = setting.value().get<int>();
            }
        } else {
            return std::unexpected(
                Error::InvalidInput("unknown overrides key '" + key + "'"));
        }
    }
    out.overrides = {{"cards", cards}, {"settings", settings}};

    if (input.copy_of.has_value() && *input.copy_of <= 0) {
        return std::unexpected(Error::InvalidInput("copy_of must be a deck id"));
    }
    return {};
}

constexpr const char* kQualifiedDeckColumns =
    "d.deck_id, d.owner_user_id, d.name, d.description, d.visibility, d.base_deck, d.mods, "
    "d.overrides, d.copy_of, d.share_code, d.created_s, d.updated_s";

constexpr const char* kSelectDeck =
    "SELECT deck_id, owner_user_id, name, description, visibility, base_deck, mods, "
    "overrides, copy_of, share_code, created_s, updated_s FROM user_decks";

/** @brief The shared FROM and WHERE of a page and its count. */
struct ListQuery {
    std::string          from_where;
    std::vector<DbValue> params;
};

VoidResult ValidateFilter(const DeckFilter& filter) {
    if (filter.visibility.has_value() && !IsValidDeckVisibility(*filter.visibility)) {
        return std::unexpected(Error::InvalidInput("invalid deck visibility filter"));
    }
    if (filter.scope.has_value() && *filter.scope != "own" && *filter.scope != "friends" &&
        *filter.scope != "public") {
        return std::unexpected(Error::InvalidInput("deck scope must be own, friends or public"));
    }
    if (filter.limit < 1 || filter.limit > kMaxListLimit) {
        return std::unexpected(Error::InvalidInput("limit must be between 1 and 100"));
    }
    if (filter.offset < 0) {
        return std::unexpected(Error::InvalidInput("offset must not be negative"));
    }
    return {};
}

ListQuery BuildListQuery(int viewer_user_id, const DeckFilter& filter) {
    ListQuery query;
    query.from_where =
        " FROM user_decks d LEFT JOIN users o ON o.id = d.owner_user_id "
        "LEFT JOIN users v ON v.id = ? WHERE ("
        "d.owner_user_id = ? OR d.visibility = 'public' OR ("
        "d.visibility = 'friends' AND o.username IS NOT NULL "
        "AND v.username IS NOT NULL AND EXISTS ("
        "SELECT 1 FROM friends f WHERE f.status = 'accepted' AND ("
        "(f.user_a = v.username AND f.user_b = o.username) OR "
        "(f.user_b = v.username AND f.user_a = o.username)))))";
    query.params = {viewer_user_id, viewer_user_id};

    if (filter.scope.has_value()) {
        if (*filter.scope == "own") {
            query.from_where += " AND d.owner_user_id = ?";
        } else {
            query.from_where += " AND d.owner_user_id <> ? AND d.visibility = ?";
        }
        query.params.push_back(viewer_user_id);
        if (*filter.scope != "own") query.params.push_back(*filter.scope);
    }
    if (filter.visibility.has_value()) {
        query.from_where += " AND d.visibility = ?";
        query.params.push_back(*filter.visibility);
    }
    if (filter.owner.has_value()) {
        query.from_where += " AND d.owner_user_id = ?";
        query.params.push_back(*filter.owner);
    }
    if (!filter.query.empty()) {
        query.from_where +=
            " AND (instr(lower(d.name), lower(?)) > 0"
            " OR instr(lower(d.description), lower(?)) > 0"
            " OR instr(lower(COALESCE(o.username, '')), lower(?)) > 0)";
        for (int match = 0; match < 3; ++match) query.params.push_back(filter.query);
    }
    return query;
}

}  // namespace

bool IsValidDeckVisibility(const std::string& visibility) {
    return visibility == "private" || visibility == "friends" || visibility == "public";
}

DeckStore::DeckStore(Database& db) : db_(db) {}

Result<int> DeckStore::Create(int owner_user_id, const DeckRow& deck) {
    if (owner_user_id <= 0) {
        return std::unexpected(Error::InvalidInput("deck owner must be a user id"));
    }
    DeckRow normalized;
    if (VoidResult checked = NormalizeDeck(deck, normalized); !checked) {
        return std::unexpected(checked.error());
    }

    return db_.RunInTxn([this, owner_user_id, &normalized](Database&) -> Result<int> {
        auto slots = Slots(owner_user_id);
        if (!slots) return std::unexpected(slots.error());
        auto used = Used(owner_user_id);
        if (!used) return std::unexpected(used.error());
        if (*used >= *slots) {
            return std::unexpected(Error::Conflict("all deck slots are in use"));
        }

        const int now = NowSeconds();
        auto insert = db_.Exec(
            "INSERT INTO user_decks (owner_user_id, name, description, visibility, "
            "base_deck, mods, overrides, copy_of, share_code, created_s, updated_s) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);",
            {owner_user_id,
             normalized.name,
             normalized.description,
             normalized.visibility,
             normalized.base_deck,
             ModsJson(normalized.mods),
             normalized.overrides.dump(),
             normalized.copy_of.has_value() ? DbValue(*normalized.copy_of) : NullValue(),
             NullValue(),
             now,
             now});
        if (!insert) return std::unexpected(insert.error());

        auto id_row = db_.QueryOne("SELECT last_insert_rowid() AS deck_id;");
        if (!id_row) return std::unexpected(id_row.error());
        if (!id_row->has_value()) {
            return std::unexpected(Error::DatabaseFail("cannot read the new deck id"));
        }
        return (*id_row)->Get<int>("deck_id");
    }).get();
}

VoidResult DeckStore::Update(int owner_user_id, int deck_id, const DeckRow& deck) {
    DeckRow normalized;
    if (VoidResult checked = NormalizeDeck(deck, normalized); !checked) {
        return std::unexpected(checked.error());
    }

    return db_.RunInTxn([this, owner_user_id, deck_id, &normalized](Database&) -> VoidResult {
        auto owned = db_.QueryOne(
            "SELECT deck_id FROM user_decks WHERE deck_id = ? AND owner_user_id = ?;",
            {deck_id, owner_user_id});
        if (!owned) return std::unexpected(owned.error());
        if (!owned->has_value()) return std::unexpected(Error::NotFound("deck not found"));

        auto update = db_.Exec(
            "UPDATE user_decks SET name = ?, description = ?, visibility = ?, "
            "base_deck = ?, mods = ?, overrides = ?, updated_s = ? WHERE deck_id = ?;",
            {normalized.name,
             normalized.description,
             normalized.visibility,
             normalized.base_deck,
             ModsJson(normalized.mods),
             normalized.overrides.dump(),
             NowSeconds(),
             deck_id});
        if (!update) return std::unexpected(update.error());
        return {};
    }).get();
}

VoidResult DeckStore::Delete(int owner_user_id, int deck_id) {
    return db_.RunInTxn([this, owner_user_id, deck_id](Database&) -> VoidResult {
        auto owned = db_.QueryOne(
            "SELECT deck_id FROM user_decks WHERE deck_id = ? AND owner_user_id = ?;",
            {deck_id, owner_user_id});
        if (!owned) return std::unexpected(owned.error());
        if (!owned->has_value()) return std::unexpected(Error::NotFound("deck not found"));

        auto remove = db_.Exec("DELETE FROM user_decks WHERE deck_id = ?;", {deck_id});
        if (!remove) return std::unexpected(remove.error());
        return {};
    }).get();
}

Result<DeckRow> DeckStore::Get(int deck_id, int viewer_user_id) const {
    const std::string sql =
        std::string(kSelectDeck) +
        " d LEFT JOIN users o ON o.id = d.owner_user_id "
        "LEFT JOIN users v ON v.id = ? WHERE d.deck_id = ? AND ("
        "d.owner_user_id = ? OR d.visibility = 'public' OR ("
        "d.visibility = 'friends' AND o.username IS NOT NULL AND v.username IS NOT NULL "
        "AND EXISTS (SELECT 1 FROM friends f WHERE f.status = 'accepted' AND ("
        "(f.user_a = v.username AND f.user_b = o.username) OR "
        "(f.user_b = v.username AND f.user_a = o.username)))));";
    auto row = db_.QueryOne(sql.c_str(), {viewer_user_id, deck_id, viewer_user_id});
    if (!row) return std::unexpected(row.error());
    if (!row->has_value()) return std::unexpected(Error::NotFound("deck not found"));
    return DeckRowFromDb(**row);
}

std::optional<DeckRow> DeckStore::Find(int deck_id) const {
    const std::string sql = std::string(kSelectDeck) + " WHERE deck_id = ?;";
    auto row = db_.QueryOne(sql.c_str(), {deck_id});
    if (!row || !row->has_value()) return std::nullopt;
    return DeckRowFromDb(**row);
}

Result<std::vector<DeckRow>> DeckStore::ListFor(int viewer_user_id,
                                                const DeckFilter& filter) const {
    if (VoidResult checked = ValidateFilter(filter); !checked) {
        return std::unexpected(checked.error());
    }

    ListQuery query = BuildListQuery(viewer_user_id, filter);
    const std::string sql =
        std::string("SELECT ") + kQualifiedDeckColumns + ", o.username AS owner_username" +
        query.from_where + " ORDER BY d.updated_s DESC, d.deck_id DESC LIMIT ? OFFSET ?;";
    query.params.push_back(filter.limit);
    query.params.push_back(filter.offset);

    auto rows = db_.Query(sql.c_str(), query.params);
    if (!rows) return std::unexpected(rows.error());

    std::vector<DeckRow> decks;
    decks.reserve(rows->size());
    for (const DbRow& row : *rows) decks.push_back(DeckRowFromDb(row));
    return decks;
}

Result<int> DeckStore::CountFor(int viewer_user_id, const DeckFilter& filter) const {
    if (VoidResult checked = ValidateFilter(filter); !checked) {
        return std::unexpected(checked.error());
    }

    const ListQuery query = BuildListQuery(viewer_user_id, filter);
    const std::string sql = "SELECT COUNT(*) AS total" + query.from_where + ";";
    auto row = db_.QueryOne(sql.c_str(), query.params);
    if (!row) return std::unexpected(row.error());
    if (!row->has_value()) return 0;
    return (*row)->GetOr<int>("total", 0);
}

VoidResult DeckStore::SetVisibility(int owner_user_id, int deck_id,
                                    const std::string& visibility) {
    if (!IsValidDeckVisibility(visibility)) {
        return std::unexpected(
            Error::InvalidInput("deck visibility must be private, friends or public"));
    }

    return db_.RunInTxn(
        [this, owner_user_id, deck_id, visibility](Database&) -> VoidResult {
            auto owned = db_.QueryOne(
                "SELECT deck_id FROM user_decks WHERE deck_id = ? AND owner_user_id = ?;",
                {deck_id, owner_user_id});
            if (!owned) return std::unexpected(owned.error());
            if (!owned->has_value()) return std::unexpected(Error::NotFound("deck not found"));

            auto update = db_.Exec(
                "UPDATE user_decks SET visibility = ?, updated_s = ? WHERE deck_id = ?;",
                {visibility, NowSeconds(), deck_id});
            if (!update) return std::unexpected(update.error());
            return {};
        }).get();
}

Result<int> DeckStore::Slots(int user_id) const {
    auto row = db_.QueryOne("SELECT slots FROM user_deck_slots WHERE user_id = ?;", {user_id});
    if (!row) return std::unexpected(row.error());
    if (!row->has_value()) return kDefaultDeckSlots;
    return (*row)->GetOr<int>("slots", kDefaultDeckSlots);
}

Result<int> DeckStore::Used(int user_id) const {
    auto row = db_.QueryOne(
        "SELECT COUNT(*) AS used FROM user_decks WHERE owner_user_id = ?;", {user_id});
    if (!row) return std::unexpected(row.error());
    if (!row->has_value()) return std::unexpected(Error::DatabaseFail("cannot count decks"));
    return (*row)->GetOr<int>("used", 0);
}

Result<SlotUnlockResult> DeckStore::UnlockSlot(int user_id,
                                              const std::string& request_id) {
    if (user_id <= 0) {
        return std::unexpected(Error::InvalidInput("slot owner must be a user id"));
    }
    if (request_id.empty() || request_id.size() > kMaxRequestIdLength) {
        return std::unexpected(
            Error::InvalidInput("slot unlock needs a short request id"));
    }

    // INFO: one RunInTxn runs wholly on the DB worker, so the ledger replay
    //       check, the balance read, the charge and the slot increment cannot
    //       interleave with another writer. The ledger row is the idempotency
    //       key, exactly as `EconomyService::Buy` uses it.
    return db_.RunInTxn(
               [this, user_id, request_id](Database&) -> Result<SlotUnlockResult> {
        auto user = db_.QueryOne("SELECT cash_balance FROM users WHERE id = ?;",
                                 {user_id});
        if (!user) return std::unexpected(user.error());
        if (!user->has_value()) return SlotUnlockResult{SlotUnlockStatus::kNoAccount};

        const std::int64_t balance = (*user)->GetOr<int>("cash_balance", 0);

        auto slots = Slots(user_id);
        if (!slots) return std::unexpected(slots.error());
        const int unlocked = *slots;

        auto ledger = db_.QueryOne(
            "SELECT amount FROM cash_ledger WHERE user_id = ? AND source = ? "
            "AND ref = ?;",
            {user_id, "deck_slot", request_id});
        if (!ledger) return std::unexpected(ledger.error());
        if (ledger->has_value()) {
            const int paid = -(*ledger)->Get<int>("amount");
            return SlotUnlockResult{SlotUnlockStatus::kOk, unlocked, paid, 0,
                                    balance, true};
        }

        const int price = NextSlotPrice(unlocked);
        if (price <= 0) {
            return SlotUnlockResult{SlotUnlockStatus::kMaxSlots, unlocked, 0, 0,
                                    balance};
        }
        if (balance < price) {
            return SlotUnlockResult{SlotUnlockStatus::kInsufficient, unlocked,
                                    price, 0, balance};
        }

        auto charge = db_.Exec(
            "INSERT INTO cash_ledger (user_id, amount, source, ref, created_at) "
            "VALUES (?, ?, 'deck_slot', ?, ?);",
            {user_id, -price, request_id, NowSeconds()});
        if (!charge) return std::unexpected(charge.error());

        auto debit = db_.Exec(
            "UPDATE users SET cash_balance = cash_balance - ? WHERE id = ?;",
            {price, user_id});
        if (!debit) return std::unexpected(debit.error());

        auto increment = db_.Exec(
            "INSERT INTO user_deck_slots (user_id, slots) VALUES (?, ?) "
            "ON CONFLICT(user_id) DO UPDATE SET slots = excluded.slots;",
            {user_id, unlocked + 1});
        if (!increment) return std::unexpected(increment.error());

        return SlotUnlockResult{SlotUnlockStatus::kOk, unlocked + 1, price, price,
                                balance - price};
    }).get();
}

Result<std::string> DeckStore::MintShareCode(int owner_user_id, int deck_id) {
    return db_.RunInTxn(
        [this, owner_user_id, deck_id](Database&) -> Result<std::string> {
            auto owned = db_.QueryOne(
                "SELECT share_code FROM user_decks WHERE deck_id = ? AND owner_user_id = ?;",
                {deck_id, owner_user_id});
            if (!owned) return std::unexpected(owned.error());
            if (!owned->has_value()) return std::unexpected(Error::NotFound("deck not found"));

            const std::string current =
                (*owned)->GetOr<std::string>("share_code", "");
            if (!current.empty()) return current;

            for (int attempt = 0; attempt < kShareMintAttempts; ++attempt) {
                const std::string code = GenerateShareCode();
                auto taken = db_.QueryOne(
                    "SELECT 1 AS taken FROM user_decks WHERE share_code = ?;", {code});
                if (!taken) return std::unexpected(taken.error());
                if (taken->has_value()) continue;

                auto update = db_.Exec(
                    "UPDATE user_decks SET share_code = ?, updated_s = ? "
                    "WHERE deck_id = ? AND owner_user_id = ?;",
                    {code, NowSeconds(), deck_id, owner_user_id});
                if (!update) return std::unexpected(update.error());
                return code;
            }
            return std::unexpected(Error::Internal("cannot mint a unique share code"));
        }).get();
}

VoidResult DeckStore::RevokeShareCode(int owner_user_id, int deck_id) {
    return db_.RunInTxn([this, owner_user_id, deck_id](Database&) -> VoidResult {
        auto owned = db_.QueryOne(
            "SELECT deck_id FROM user_decks WHERE deck_id = ? AND owner_user_id = ?;",
            {deck_id, owner_user_id});
        if (!owned) return std::unexpected(owned.error());
        if (!owned->has_value()) return std::unexpected(Error::NotFound("deck not found"));

        auto update = db_.Exec(
            "UPDATE user_decks SET share_code = NULL, updated_s = ? WHERE deck_id = ?;",
            {NowSeconds(), deck_id});
        if (!update) return std::unexpected(update.error());
        return {};
    }).get();
}

std::optional<DeckRow> DeckStore::FindByShareCode(const std::string& code) const {
    if (code.empty()) return std::nullopt;
    const std::string sql = std::string(kSelectDeck) + " WHERE share_code = ?;";
    auto row = db_.QueryOne(sql.c_str(), {code});
    if (!row || !row->has_value()) return std::nullopt;
    return DeckRowFromDb(**row);
}

}  // namespace uni::decks
