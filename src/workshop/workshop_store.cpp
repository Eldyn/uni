#include "workshop/workshop_store.hpp"

#include <logger.hpp>

#include <nlohmann/json.hpp>

#include <ctime>
#include <utility>

namespace workshop {
namespace {

int NowSeconds() { return static_cast<int>(std::time(nullptr)); }

std::string ToJsonArray(const std::vector<std::string>& values) {
    return nlohmann::json(values).dump();
}

std::vector<std::string> FromJsonArray(const std::string& text) {
    const nlohmann::json parsed = nlohmann::json::parse(text, nullptr, false);
    std::vector<std::string> values;
    if (!parsed.is_array()) return values;
    for (const nlohmann::json& entry : parsed) {
        if (entry.is_string()) values.push_back(entry.get<std::string>());
    }
    return values;
}

WorkshopMod RowToMod(const DbRow& row) {
    WorkshopMod mod;
    mod.mod_id = row.Get<std::string>("mod_id");
    mod.owner_user_id = row.Get<int>("owner_user_id");
    mod.origin = row.Get<std::string>("origin");
    mod.visibility = row.Get<std::string>("visibility");
    mod.status = row.Get<std::string>("status");
    mod.version = row.Get<std::string>("version");
    mod.bundle_hash = row.Get<std::string>("bundle_hash");
    mod.bundle_bytes = row.Get<int>("bundle_bytes");
    mod.storage_key = row.Get<std::string>("storage_key");
    mod.created_s = row.GetOr<int>("created_s", 0);
    mod.updated_s = row.GetOr<int>("updated_s", 0);
    mod.published_s = row.GetOr<int>("published_s", 0);
    mod.entitlement_required = row.GetOr<int>("entitlement_required", 0) != 0;
    mod.author_user_id = row.GetOr<int>("author_user_id", mod.owner_user_id);
    mod.author_username = row.GetOr<std::string>("author_username", "");
    mod.version_count = row.GetOr<int>("version_count", 1);
    WorkshopIdentity& identity = mod.identity;
    identity.name = row.GetOr<std::string>("name", "");
    identity.summary = row.GetOr<std::string>("summary", "");
    identity.description_md = row.GetOr<std::string>("description_md", "");
    identity.credits = row.GetOr<std::string>("credits", "");
    identity.capsule_hash = row.GetOr<std::string>("capsule_hash", "");
    identity.gallery_hashes =
        FromJsonArray(row.GetOr<std::string>("gallery_hashes", "[]"));
    identity.tags = FromJsonArray(row.GetOr<std::string>("tags", "[]"));
    identity.needs_identity = row.GetOr<int>("needs_identity", 0) != 0;
    mod.players = row.GetOr<int>("players", 0);
    mod.owned = row.GetOr<int>("owned", 0) != 0;
    mod.published_version = row.GetOr<std::string>("published_version", "");
    mod.published_bundle_hash =
        row.GetOr<std::string>("published_bundle_hash", "");
    mod.published_bundle_bytes = row.GetOr<int>("published_bundle_bytes", 0);
    WorkshopIdentity& published = mod.published_identity;
    published.name = row.GetOr<std::string>("published_name", "");
    published.summary = row.GetOr<std::string>("published_summary", "");
    published.description_md =
        row.GetOr<std::string>("published_description_md", "");
    published.credits = row.GetOr<std::string>("published_credits", "");
    published.capsule_hash =
        row.GetOr<std::string>("published_capsule_hash", "");
    published.gallery_hashes =
        FromJsonArray(row.GetOr<std::string>("published_gallery_hashes", "[]"));
    published.needs_identity =
        row.GetOr<int>("published_needs_identity", 0) != 0;
    return mod;
}

bool ValidVisibility(std::string_view visibility) {
    return visibility == "private" || visibility == "public" ||
           visibility == "whitelist" || visibility == "friends";
}

bool IsReviewableVisibility(std::string_view visibility) {
    return visibility == "public" || visibility == "friends";
}

std::string_view TrimText(std::string_view text) {
    const std::size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    const std::size_t last = text.find_last_not_of(" \t\r\n");
    return text.substr(first, last - first + 1);
}

}  // namespace

WorkshopStore::WorkshopStore(Database& db, std::set<std::string> official_ids)
    : db_(db), official_ids_(std::move(official_ids)) {}

VoidResult WorkshopStore::Upsert(const WorkshopMod& mod) {
    const int now = NowSeconds();
    // INFO: RunInTxn runs BEGIN..COMMIT wholly on the single DB worker, so the
    //       mod row and its version row appear together and no statement from
    //       another request joins the transaction.
    return db_.RunInTxn([&](Database& db) -> VoidResult {
        auto result = db.Exec(
            "INSERT INTO workshop_mods (mod_id, owner_user_id, origin, visibility, "
            "status, version, bundle_hash, bundle_bytes, storage_key, created_s, "
            "updated_s, published_s, entitlement_required, author_user_id, name, "
            "summary, description_md, credits, capsule_hash, gallery_hashes, tags, "
            "needs_identity, published_version, published_bundle_hash, "
            "published_bundle_bytes, published_name, published_summary, "
            "published_description_md, published_credits, published_capsule_hash, "
            "published_gallery_hashes, published_needs_identity) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, NULLIF(?, ''), ?, ?, "
            "?, ?, ?, ?, ?, NULLIF(?, ''), NULLIF(?, ''), ?, NULLIF(?, ''), ?, ?, "
            "NULLIF(?, ''), NULLIF(?, ''), ?, ?) "
            "ON CONFLICT(mod_id) DO UPDATE SET "
            "owner_user_id=excluded.owner_user_id, origin=excluded.origin, "
            "visibility=excluded.visibility, status=excluded.status, "
            "version=excluded.version, bundle_hash=excluded.bundle_hash, "
            "bundle_bytes=excluded.bundle_bytes, storage_key=excluded.storage_key, "
            "updated_s=excluded.updated_s, published_s=excluded.published_s, "
            "entitlement_required=excluded.entitlement_required, "
            // INFO: these fields come from the bundle, so a new version
            //       replaces them. Tags have no bundle source: a future edit
            //       route owns them, so an upload leaves them alone.
            "author_user_id=COALESCE(workshop_mods.author_user_id, "
            "excluded.author_user_id), "
            "name=excluded.name, "
            "summary=excluded.summary, "
            "description_md=excluded.description_md, "
            "credits=excluded.credits, "
            "needs_identity=excluded.needs_identity, "
            "capsule_hash=excluded.capsule_hash, "
            "gallery_hashes=excluded.gallery_hashes, "
            "published_version=excluded.published_version, "
            "published_bundle_hash=excluded.published_bundle_hash, "
            "published_bundle_bytes=excluded.published_bundle_bytes, "
            "published_name=excluded.published_name, "
            "published_summary=excluded.published_summary, "
            "published_description_md=excluded.published_description_md, "
            "published_credits=excluded.published_credits, "
            "published_capsule_hash=excluded.published_capsule_hash, "
            "published_gallery_hashes=excluded.published_gallery_hashes, "
            "published_needs_identity=excluded.published_needs_identity;",
            {mod.mod_id, mod.owner_user_id, mod.origin, mod.visibility, mod.status,
             mod.version, mod.bundle_hash, mod.bundle_bytes, mod.storage_key,
             mod.created_s > 0 ? mod.created_s : now, now,
             mod.published_s, mod.entitlement_required ? 1 : 0,
             mod.owner_user_id, mod.identity.name, mod.identity.summary,
             mod.identity.description_md, mod.identity.credits,
             mod.identity.capsule_hash, ToJsonArray(mod.identity.gallery_hashes),
             ToJsonArray(mod.identity.tags),
             mod.identity.needs_identity ? 1 : 0,
             mod.published_version, mod.published_bundle_hash,
             mod.published_bundle_bytes, mod.published_identity.name,
             mod.published_identity.summary,
             mod.published_identity.description_md,
             mod.published_identity.credits,
             mod.published_identity.capsule_hash,
             ToJsonArray(mod.published_identity.gallery_hashes),
             mod.published_identity.needs_identity ? 1 : 0});
        if (!result) return result;

        return db.Exec(
            "INSERT OR REPLACE INTO workshop_versions "
            "(mod_id, version, bundle_hash, bundle_bytes, storage_key, created_s) "
            "VALUES (?, ?, ?, ?, ?, ?);",
            {mod.mod_id, mod.version, mod.bundle_hash, mod.bundle_bytes,
             mod.storage_key, now});
    }).get();
}

std::optional<WorkshopMod> WorkshopStore::Get(std::string_view mod_id) {
    auto row = db_.QueryOne(
        "SELECT m.*, u.username AS author_username, "
        "(SELECT COUNT(*) FROM workshop_entitlements AS p "
        " WHERE p.mod_id = m.mod_id) AS players "
        "FROM workshop_mods AS m "
        "LEFT JOIN users AS u ON u.id = m.author_user_id WHERE m.mod_id = ?;",
        {std::string(mod_id)});
    if (!row || !row.value()) return std::nullopt;
    return RowToMod(*row.value());
}

std::vector<WorkshopMod> WorkshopStore::ListPendingIdentity(std::size_t limit) {
    const char* sql =
        limit == 0
            ? "SELECT m.*, u.username AS author_username FROM workshop_mods AS m "
              "LEFT JOIN users AS u ON u.id = m.author_user_id "
              "WHERE m.name IS NULL ORDER BY m.mod_id;"
            : "SELECT m.*, u.username AS author_username FROM workshop_mods AS m "
              "LEFT JOIN users AS u ON u.id = m.author_user_id "
              "WHERE m.name IS NULL ORDER BY m.mod_id LIMIT ?;";
    std::vector<DbValue> args;
    if (limit > 0) args.push_back(static_cast<int>(limit));
    auto rows = db_.Query(sql, args);
    std::vector<WorkshopMod> result;
    if (!rows) return result;
    for (const DbRow& row : *rows) result.push_back(RowToMod(row));
    return result;
}

VoidResult WorkshopStore::SetIdentityIfPending(std::string_view mod_id,
                                               const WorkshopIdentity& identity) {
    return db_.Exec(
        "UPDATE workshop_mods SET name = ?, summary = ?, description_md = ?, "
        "credits = NULLIF(?, ''), capsule_hash = NULLIF(?, ''), "
        "gallery_hashes = ?, needs_identity = ? "
        "WHERE mod_id = ? AND name IS NULL;",
        {identity.name, identity.summary, identity.description_md, identity.credits,
         identity.capsule_hash, ToJsonArray(identity.gallery_hashes),
         identity.needs_identity ? 1 : 0, std::string(mod_id)});
}

WorkshopMod ResolveForViewer(const WorkshopMod& mod,
                             const WorkshopViewer& viewer) {
    if (viewer.user_id == mod.owner_user_id) return mod;
    // INFO: an item that was never approved keeps the old behaviour, so the
    //       current upload is all there is to show.
    if (mod.status == "published" || mod.published_version.empty()) return mod;
    WorkshopMod shown = mod;
    shown.version = mod.published_version;
    shown.bundle_hash = mod.published_bundle_hash;
    shown.bundle_bytes = mod.published_bundle_bytes;
    shown.status = "published";
    shown.identity = mod.published_identity;
    // INFO: tags belong to the item, not to one bundle, so they do not move.
    shown.identity.tags = mod.identity.tags;
    return shown;
}

std::vector<WorkshopMod> WorkshopStore::ListUsable(const WorkshopViewer& viewer) {
    return List(viewer, true);
}

std::vector<WorkshopMod> WorkshopStore::ListVisible(
    const WorkshopViewer& viewer) {
    return List(viewer, false);
}

std::vector<WorkshopMod> WorkshopStore::List(const WorkshopViewer& viewer,
                                             bool usable_only) {
    // INFO: one query with EXISTS replaces a CanView call per row, so listing
    //       does not grow a query per mod, and `players` is a counted subquery
    //       over the entitlement index rather than one read per row. A public
    //       row whose current upload waits for review still lists while an
    //       approved copy serves.
    const std::string sql = std::string(
        "SELECT m.*, u.username AS author_username, "
        "(m.owner_user_id = ? OR EXISTS ("
        "  SELECT 1 FROM workshop_entitlements AS o "
        "  WHERE o.mod_id = m.mod_id AND o.user_id = ?)) AS owned, "
        "(SELECT COUNT(*) FROM workshop_entitlements AS p "
        " WHERE p.mod_id = m.mod_id) AS players "
        "FROM workshop_mods AS m "
        "LEFT JOIN users AS u ON u.id = m.author_user_id "
        "WHERE m.status != 'blocked' AND ("
        "  m.owner_user_id = ? "
        "  OR (m.status != 'taken_down' AND ("
        "    (m.visibility = 'public' AND (m.status = 'published' OR ("
        "        m.published_version IS NOT NULL AND m.published_version != ''))) "
        "    OR (m.visibility = 'whitelist' "
        "        AND m.status NOT IN ('rejected', 'taken_down') AND EXISTS ("
        "        SELECT 1 FROM workshop_access AS a "
        "        WHERE a.mod_id = m.mod_id AND a.user_id = ?)) "
        "    OR (m.visibility = 'friends' AND m.status = 'published' AND EXISTS ("
        "        SELECT 1 FROM friends AS f "
        "        JOIN users AS u ON u.id = m.owner_user_id "
        "        WHERE f.status = 'accepted' "
        "          AND ((f.user_a = ? AND f.user_b = u.username) "
        "            OR (f.user_b = ? AND f.user_a = u.username)))))) "
        ")") + (usable_only
                   ? " AND (m.owner_user_id = ? OR m.entitlement_required = 0 "
                     "OR EXISTS ("
                     "    SELECT 1 FROM workshop_entitlements AS e "
                     "    WHERE e.user_id = ? AND e.mod_id = m.mod_id))"
                   : "")
        + " ORDER BY m.updated_s DESC, m.mod_id ASC;";
    std::vector<DbValue> args{viewer.user_id, viewer.user_id, viewer.user_id,
                              viewer.user_id, viewer.username, viewer.username};
    if (usable_only) {
        args.push_back(viewer.user_id);
        args.push_back(viewer.user_id);
    }
    auto rows = db_.Query(sql.c_str(), args);
    std::vector<WorkshopMod> result;
    if (!rows) return result;
    result.reserve(rows->size());
    for (const DbRow& row : *rows) {
        result.push_back(ResolveForViewer(RowToMod(row), viewer));
    }
    return result;
}

std::optional<WorkshopViewer> WorkshopStore::ViewerFor(
    std::string_view username) {
    if (username.empty()) return std::nullopt;
    auto row = db_.QueryOne(
        "SELECT id, username FROM users WHERE username = ?;",
        {std::string(username)});
    if (!row || !row.value().has_value()) return std::nullopt;
    const DbRow& found = row.value().value();
    return WorkshopViewer{found.Get<int>("id"),
                          found.Get<std::string>("username")};
}

BundleState WorkshopStore::PersistentBundle(std::string_view mod_id,
                                            std::string_view version,
                                            std::string_view bundle_hash) {
    // INFO: a public row keeps the copy it serves. That is the current version
    //       while the row is published, and the published version while a new
    //       upload waits for review.
    auto row = db_.QueryOne(
        "SELECT 1 FROM workshop_mods WHERE mod_id = ? AND visibility = 'public' "
        "AND ((status = 'published' AND version = ? AND bundle_hash = ?) "
        "  OR (status != 'published' AND published_version = ? "
        "      AND published_bundle_hash = ?));",
        {std::string(mod_id), std::string(version), std::string(bundle_hash),
         std::string(version), std::string(bundle_hash)});
    if (!row) {
        // INFO: a failed read must not read as "no such copy": that would drop
        //       a live copy from the total and delete it at the next boot.
        Logger::Warn("[Workshop] cannot read the current bundle of ", mod_id,
                     "@", version, ": ", row.error().message);
        return BundleState::kUnknown;
    }
    return row.value().has_value() ? BundleState::kPresent
                                   : BundleState::kAbsent;
}

VoidResult WorkshopStore::SetVisibility(std::string_view mod_id,
                                        int owner_user_id,
                                        std::string_view visibility) {
    if (!ValidVisibility(visibility)) {
        return std::unexpected(Error::InvalidInput("unknown visibility"));
    }
    const std::string id(mod_id);
    const std::string next(visibility);
    // INFO: the read and the write share one transaction, so the status test
    //       and the visibility change cannot see two different rows.
    return db_.RunInTxn([&](Database& db) -> VoidResult {
        auto row = db.QueryOne(
            "SELECT owner_user_id, visibility, status, version "
            "FROM workshop_mods WHERE mod_id = ?;",
            {id});
        if (!row) return std::unexpected(row.error());
        if (!row->has_value() ||
            row->value().Get<int>("owner_user_id") != owner_user_id) {
            return std::unexpected(Error::NotFound("mod not found"));
        }
        const DbRow& found = row->value();
        std::string status = found.Get<std::string>("status");
        const bool was_reviewable = IsReviewableVisibility(
            found.Get<std::string>("visibility"));
        // INFO: a visibility change never publishes. Bytes uploaded while the
        //       item was private or whitelist were never reviewed, so a
        //       `published` row only survives the move into public or friends
        //       when an approval of this exact version is on record. Anything
        //       else waits in `draft` for the approve path. With a separate
        //       published copy, this rule keeps holding: it governs the
        //       current row, not the copy players keep.
        if (IsReviewableVisibility(next) && !was_reviewable &&
            status == "published") {
            auto approved = db.QueryOne(
                "SELECT 1 FROM workshop_audit WHERE mod_id = ? AND "
                "action = 'approve' AND version = ?;",
                {id, found.Get<std::string>("version")});
            if (!approved) return std::unexpected(approved.error());
            if (!approved->has_value()) status = "draft";
        }
        return db.Exec(
            "UPDATE workshop_mods SET visibility = ?, status = ?, updated_s = ? "
            "WHERE mod_id = ?;",
            {next, status, NowSeconds(), id});
    }).get();
}

VoidResult WorkshopStore::Moderate(std::string_view mod_id, int actor_user_id,
                                   std::string_view action,
                                   std::string_view reason) {
    const bool approve = action == kActionApprove;
    const bool reject = action == kActionReject;
    const bool takedown = action == kActionTakedown;
    const bool block = action == kActionBlock;
    const bool revert = action == kActionRevert;
    if (!approve && !reject && !takedown && !block && !revert) {
        return std::unexpected(Error::InvalidInput("unknown moderation action"));
    }
    const std::string note(TrimText(reason));
    if (!approve && note.empty()) {
        return std::unexpected(Error::InvalidInput("a reason is required"));
    }
    if (note.size() > kMaxModerationReasonBytes) {
        return std::unexpected(Error::InvalidInput("the reason is too long"));
    }
    const std::string id(mod_id);
    const std::string action_name(action);
    // INFO: the status change and the audit row commit together, so a failed
    //       audit write leaves the item in its previous state.
    return db_.RunInTxn([&](Database& db) -> VoidResult {
        auto row = db.QueryOne(
            "SELECT owner_user_id, visibility, status, version, bundle_hash, "
            "bundle_bytes, published_s, published_version, name, summary, "
            "description_md, credits, capsule_hash, gallery_hashes, "
            "needs_identity FROM workshop_mods WHERE mod_id = ?;",
            {id});
        if (!row) return std::unexpected(row.error());
        if (!row->has_value()) {
            return std::unexpected(Error::NotFound("mod not found"));
        }
        const DbRow& found = row->value();
        const std::string visibility = found.Get<std::string>("visibility");
        const std::string status = found.Get<std::string>("status");
        const std::string version = found.Get<std::string>("version");
        std::string next;
        if (approve || reject) {
            if (!IsReviewableVisibility(visibility) || status != "draft") {
                return std::unexpected(
                    Error::Conflict("the item is not awaiting review"));
            }
            // INFO: `kSystemActor` is not an account, so the script route may
            //       approve; an operator account may not approve its own item.
            if (approve && actor_user_id != kSystemActor &&
                actor_user_id == found.Get<int>("owner_user_id")) {
                return std::unexpected(
                    Error::Conflict("an owner cannot approve their own item"));
            }
            next = approve ? "published" : "rejected";
        } else if (takedown) {
            // INFO: an item in review still serves its approved copy, so a
            //       takedown reaches it too; otherwise players would keep a
            //       copy no decision can retract.
            if (status != "published" &&
                found.GetOr<std::string>("published_version", "").empty()) {
                return std::unexpected(
                    Error::Conflict("the item is not serving players"));
            }
            next = "taken_down";
        } else if (block) {
            if (status == "blocked") {
                return std::unexpected(
                    Error::Conflict("the item is already blocked"));
            }
            next = "blocked";
        } else {
            if (status == "draft") {
                return std::unexpected(
                    Error::Conflict("the item is already a draft"));
            }
            next = "draft";
        }
        const int now = NowSeconds();
        const int published_s =
            approve ? now : found.GetOr<int>("published_s", 0);
        // INFO: an approval swaps the served copy to the current version in the
        //       same UPDATE that sets the status, so no reader sees one without
        //       the other. Reject and revert leave the approved copy in place.
        //       A takedown or block clears it so nothing serves; the owner still
        //       sees a taken-down row, while `blocked` is the hard hide.
        VoidResult updated;
        if (approve) {
            updated = db.Exec(
                "UPDATE workshop_mods SET status = 'published', updated_s = ?, "
                "published_s = ?, published_version = ?, "
                "published_bundle_hash = ?, published_bundle_bytes = ?, "
                "published_name = NULLIF(?, ''), published_summary = ?, "
                "published_description_md = ?, published_credits = NULLIF(?, ''), "
                "published_capsule_hash = NULLIF(?, ''), "
                "published_gallery_hashes = ?, published_needs_identity = ? "
                "WHERE mod_id = ?;",
                {now, now, version, found.Get<std::string>("bundle_hash"),
                 found.Get<int>("bundle_bytes"),
                 found.GetOr<std::string>("name", ""),
                 found.GetOr<std::string>("summary", ""),
                 found.GetOr<std::string>("description_md", ""),
                 found.GetOr<std::string>("credits", ""),
                 found.GetOr<std::string>("capsule_hash", ""),
                 found.GetOr<std::string>("gallery_hashes", "[]"),
                 found.GetOr<int>("needs_identity", 0), id});
        } else if (takedown || block) {
            updated = db.Exec(
                "UPDATE workshop_mods SET status = ?, updated_s = ?, "
                "published_version = NULL, published_bundle_hash = NULL, "
                "published_bundle_bytes = 0, published_name = NULL, "
                "published_summary = NULL, published_description_md = NULL, "
                "published_credits = NULL, published_capsule_hash = NULL, "
                "published_gallery_hashes = '[]', published_needs_identity = 0 "
                "WHERE mod_id = ?;",
                {next, now, id});
        } else {
            updated = db.Exec(
                "UPDATE workshop_mods SET status = ?, updated_s = ?, "
                "published_s = ? WHERE mod_id = ?;",
                {next, now, published_s, id});
        }
        if (!updated) return updated;
        return db.Exec(
            "INSERT INTO workshop_audit (at_s, actor_user_id, action, mod_id, "
            "version, reason) VALUES (?, ?, ?, ?, ?, ?);",
            {now, actor_user_id, action_name, id, version, note});
    }).get();
}

std::optional<ModerationEntry> WorkshopStore::LatestModeration(
    std::string_view mod_id) {
    auto row = db_.QueryOne(
        "SELECT at_s, actor_user_id, action, version, reason FROM workshop_audit "
        "WHERE mod_id = ? ORDER BY id DESC LIMIT 1;",
        {std::string(mod_id)});
    if (!row || !row.value()) return std::nullopt;
    const DbRow& found = row.value().value();
    ModerationEntry entry;
    entry.at_s = found.Get<int>("at_s");
    entry.actor_user_id = found.Get<int>("actor_user_id");
    entry.action = found.Get<std::string>("action");
    entry.version = found.Get<std::string>("version");
    entry.reason = found.Get<std::string>("reason");
    return entry;
}

std::vector<WorkshopMod> WorkshopStore::ListReviewQueue(int limit, int offset) {
    if (limit < 1) return {};
    if (offset < 0) offset = 0;
    auto rows = db_.Query(
        "SELECT m.*, u.username AS author_username, "
        "(SELECT COUNT(*) FROM workshop_versions AS v "
        " WHERE v.mod_id = m.mod_id) AS version_count "
        "FROM workshop_mods AS m "
        "LEFT JOIN users AS u ON u.id = m.author_user_id "
        "WHERE m.status = 'draft' AND m.visibility IN ('public', 'friends') "
        "ORDER BY m.created_s ASC, m.mod_id ASC LIMIT ? OFFSET ?;",
        {limit, offset});
    std::vector<WorkshopMod> result;
    if (!rows) return result;
    result.reserve(rows->size());
    for (const DbRow& row : *rows) result.push_back(RowToMod(row));
    return result;
}

int WorkshopStore::CountReviewQueue() {
    auto row = db_.QueryOne(
        "SELECT COUNT(*) AS total FROM workshop_mods "
        "WHERE status = 'draft' AND visibility IN ('public', 'friends');",
        {});
    if (!row || !row.value()) return 0;
    return row.value()->Get<int>("total");
}

VoidResult WorkshopStore::SetAccess(std::string_view mod_id, int owner_user_id,
                                    const std::vector<int>& user_ids) {
    const auto mod = Get(mod_id);
    if (!mod || mod->owner_user_id != owner_user_id) {
        return std::unexpected(Error::NotFound("mod not found"));
    }
    const int now = NowSeconds();
    const std::string id(mod_id);
    // INFO: the clear and the re-grant commit together, so a reader never sees
    //       the whitelist emptied.
    return db_.RunInTxn([&](Database& db) -> VoidResult {
        auto cleared = db.Exec("DELETE FROM workshop_access WHERE mod_id = ?;",
                               {id});
        if (!cleared) return cleared;
        for (int user_id : user_ids) {
            auto inserted = db.Exec(
                "INSERT OR IGNORE INTO workshop_access (mod_id, user_id, granted_s) "
                "VALUES (?, ?, ?);",
                {id, user_id, now});
            if (!inserted) return inserted;
        }
        return {};
    }).get();
}

VoidResult WorkshopStore::Delete(std::string_view mod_id, int owner_user_id) {
    const auto mod = Get(mod_id);
    if (!mod || mod->owner_user_id != owner_user_id) {
        return std::unexpected(Error::NotFound("mod not found"));
    }
    const std::string id(mod_id);
    return db_.RunInTxn([&](Database& db) -> VoidResult {
        // INFO: version rows describe objects on disk. Leaving them behind kept
        //       the objects alive with no row that could ever reclaim them.
        auto versions = db.Exec("DELETE FROM workshop_versions WHERE mod_id = ?;",
                                {id});
        if (!versions) return versions;
        return db.Exec("DELETE FROM workshop_mods WHERE mod_id = ?;", {id});
    }).get();
}

std::optional<WorkshopVersion> WorkshopStore::Version(std::string_view mod_id,
                                                      std::string_view version) {
    auto row = db_.QueryOne(
        "SELECT version, bundle_hash, bundle_bytes, created_s "
        "FROM workshop_versions WHERE mod_id = ? AND version = ?;",
        {std::string(mod_id), std::string(version)});
    if (!row || !row.value()) return std::nullopt;
    const DbRow& found = *row.value();
    WorkshopVersion result;
    result.version = found.Get<std::string>("version");
    result.bundle_hash = found.Get<std::string>("bundle_hash");
    result.bundle_bytes = found.Get<int>("bundle_bytes");
    result.created_s = found.GetOr<int>("created_s", 0);
    return result;
}

VoidResult WorkshopStore::RollbackTo(std::string_view mod_id,
                                     std::string_view version,
                                     const WorkshopIdentity& identity,
                                     int actor_user_id,
                                     std::string_view reason) {
    const std::string id(mod_id);
    const std::string wanted(version);
    const std::string note(TrimText(reason));
    if (note.empty()) {
        return std::unexpected(Error::InvalidInput("a reason is required"));
    }
    if (note.size() > kMaxModerationReasonBytes) {
        return std::unexpected(Error::InvalidInput("the reason is too long"));
    }
    // INFO: the version lookup and the pointer move commit together, so no
    //       delete of that version can land between them.
    return db_.RunInTxn([&](Database& db) -> VoidResult {
        auto row = db.QueryOne(
            "SELECT bundle_hash, bundle_bytes, storage_key FROM workshop_versions "
            "WHERE mod_id = ? AND version = ?;",
            {id, wanted});
        if (!row) return std::unexpected(row.error());
        if (!row->has_value()) {
            return std::unexpected(Error::NotFound("version not found"));
        }
        const DbRow& found = row->value();
        auto current = db.QueryOne(
            "SELECT status FROM workshop_mods WHERE mod_id = ?;", {id});
        if (!current) return std::unexpected(current.error());
        if (!current->has_value()) {
            return std::unexpected(Error::NotFound("mod not found"));
        }
        // INFO: other bytes are served from now on and nobody reviewed them,
        //       so the item returns to review. A blocked item stays blocked.
        const std::string status =
            current->value().Get<std::string>("status") == "blocked"
                ? "blocked"
                : "draft";
        const int now = NowSeconds();
        const std::string bundle_hash = found.Get<std::string>("bundle_hash");
        const int bundle_bytes = found.Get<int>("bundle_bytes");
        const std::string storage_key = found.Get<std::string>("storage_key");
        const std::string gallery = ToJsonArray(identity.gallery_hashes);
        // INFO: the text and the pictures move with the version; otherwise the
        //       row names a bundle it no longer points at and every art request
        //       404s. A row that was serving players moves its published copy
        //       too, so players follow the rollback.
        auto moved = db.Exec(
            "UPDATE workshop_mods SET version = ?, bundle_hash = ?, "
            "bundle_bytes = ?, storage_key = ?, name = NULLIF(?, ''), summary = ?, "
            "description_md = ?, credits = NULLIF(?, ''), "
            "capsule_hash = NULLIF(?, ''), gallery_hashes = ?, needs_identity = ?, "
            "published_version = CASE WHEN status = 'published' THEN ? "
            "  ELSE published_version END, "
            "published_bundle_hash = CASE WHEN status = 'published' THEN ? "
            "  ELSE published_bundle_hash END, "
            "published_bundle_bytes = CASE WHEN status = 'published' THEN ? "
            "  ELSE published_bundle_bytes END, "
            "published_name = CASE WHEN status = 'published' THEN NULLIF(?, '') "
            "  ELSE published_name END, "
            "published_summary = CASE WHEN status = 'published' THEN ? "
            "  ELSE published_summary END, "
            "published_description_md = CASE WHEN status = 'published' THEN ? "
            "  ELSE published_description_md END, "
            "published_credits = CASE WHEN status = 'published' THEN NULLIF(?, '') "
            "  ELSE published_credits END, "
            "published_capsule_hash = CASE WHEN status = 'published' "
            "  THEN NULLIF(?, '') ELSE published_capsule_hash END, "
            "published_gallery_hashes = CASE WHEN status = 'published' THEN ? "
            "  ELSE published_gallery_hashes END, "
            "published_needs_identity = CASE WHEN status = 'published' THEN ? "
            "  ELSE published_needs_identity END, "
            "status = ?, updated_s = ? WHERE mod_id = ?;",
            {wanted, bundle_hash, bundle_bytes, storage_key, identity.name,
             identity.summary, identity.description_md, identity.credits,
             identity.capsule_hash, gallery, identity.needs_identity ? 1 : 0,
             wanted, bundle_hash, bundle_bytes, identity.name, identity.summary,
             identity.description_md, identity.credits, identity.capsule_hash,
             gallery, identity.needs_identity ? 1 : 0, status, now, id});
        if (!moved) return moved;
        return db.Exec(
            "INSERT INTO workshop_audit (at_s, actor_user_id, action, mod_id, "
            "version, reason) VALUES (?, ?, ?, ?, ?, ?);",
            {now, actor_user_id, std::string(kActionRollback), id, wanted, note});
    }).get();
}

std::vector<WorkshopVersion> WorkshopStore::Versions(std::string_view mod_id) {
    auto rows = db_.Query(
        "SELECT version, bundle_hash, bundle_bytes, created_s "
        "FROM workshop_versions WHERE mod_id = ? ORDER BY created_s DESC;",
        {std::string(mod_id)});
    std::vector<WorkshopVersion> result;
    if (!rows) return result;
    for (const DbRow& row : *rows) {
        WorkshopVersion version;
        version.version = row.Get<std::string>("version");
        version.bundle_hash = row.Get<std::string>("bundle_hash");
        version.bundle_bytes = row.Get<int>("bundle_bytes");
        version.created_s = row.GetOr<int>("created_s", 0);
        result.push_back(std::move(version));
    }
    return result;
}

std::int64_t WorkshopStore::OwnerBytes(int owner_user_id) {
    // INFO: count every retained version, not just the current one: each
    //       version is a separate encrypted object on disk, and a quota that
    //       ignored them let one account write far past it.
    auto row = db_.QueryOne(
        "SELECT COALESCE(SUM(v.bundle_bytes), 0) AS total "
        "FROM workshop_versions v JOIN workshop_mods m ON m.mod_id = v.mod_id "
        "WHERE m.owner_user_id = ?;",
        {owner_user_id});
    if (!row || !row.value()) return 0;
    return static_cast<std::int64_t>(row.value()->Get<int>("total"));
}

std::optional<std::string> WorkshopStore::UploadHash(
    int user_id, std::string_view request_id) {
    auto row = db_.QueryOne(
        "SELECT bundle_hash FROM workshop_uploads "
        "WHERE user_id = ? AND request_id = ?;",
        {user_id, std::string(request_id)});
    if (!row || !row.value()) return std::nullopt;
    return row.value()->Get<std::string>("bundle_hash");
}

VoidResult WorkshopStore::RecordUpload(int user_id, std::string_view request_id,
                                       std::string_view mod_id,
                                       std::string_view version,
                                       std::string_view bundle_hash) {
    return db_.Exec(
        "INSERT OR IGNORE INTO workshop_uploads "
        "(user_id, request_id, mod_id, version, bundle_hash, created_s) "
        "VALUES (?, ?, ?, ?, ?, ?);",
        {user_id, std::string(request_id), std::string(mod_id),
         std::string(version), std::string(bundle_hash), NowSeconds()});
}

bool WorkshopStore::IsEntitled(int user_id, std::string_view mod_id) {
    auto row = db_.QueryOne(
        "SELECT 1 FROM workshop_entitlements WHERE user_id = ? AND mod_id = ?;",
        {user_id, std::string(mod_id)});
    return row && row.value().has_value();
}

VoidResult WorkshopStore::GrantFree(int user_id, std::string_view mod_id) {
    return GrantEntitlement(user_id, mod_id, "free",
                            std::to_string(user_id) + ":" + std::string(mod_id));
}

int WorkshopStore::Players(std::string_view mod_id) {
    auto row = db_.QueryOne(
        "SELECT COUNT(*) AS players FROM workshop_entitlements "
        "WHERE mod_id = ?;",
        {std::string(mod_id)});
    if (!row || !row.value()) return 0;
    return row.value()->Get<int>("players");
}

std::map<std::string, int> WorkshopStore::RecentPlayers(int since_s) {
    std::map<std::string, int> gained;
    auto rows = db_.Query(kRecentPlayersSql, {since_s});
    if (!rows) return gained;
    for (const DbRow& row : *rows) {
        gained[row.Get<std::string>("mod_id")] = row.Get<int>("gained");
    }
    return gained;
}

VoidResult WorkshopStore::GrantEntitlement(int user_id, std::string_view mod_id,
                                           std::string_view source,
                                           std::string_view ref) {
    return db_.Exec(
        "INSERT OR IGNORE INTO workshop_entitlements "
        "(user_id, mod_id, source, ref, granted_s) VALUES (?, ?, ?, ?, ?);",
        {user_id, std::string(mod_id), std::string(source), std::string(ref),
         NowSeconds()});
}

bool WorkshopStore::CanView(const WorkshopViewer& viewer,
                            const WorkshopMod& mod) {
    if (IsOfficial(mod.mod_id)) return true;
    if (mod.status == "blocked") return false;
    if (mod.owner_user_id == viewer.user_id) return true;
    // INFO: a moderation decision holds on every route. A taken-down item
    //       serves nothing. A rejected item is hidden unless it still serves an
    //       approved copy, which a rejection leaves in place.
    if (mod.status == "taken_down") return false;
    if (mod.status == "rejected" && mod.published_version.empty()) return false;
    if (mod.visibility == "private") return false;
    // INFO: a public row in review still serves its approved copy, so the
    //       gate reads the same resolved view the routes show.
    const WorkshopMod shown = ResolveForViewer(mod, viewer);
    if (shown.visibility == "public") {
        if (shown.status != "published") return false;
    } else if (shown.visibility == "whitelist") {
        if (!HasAccess(viewer.user_id, mod.mod_id)) return false;
    } else if (shown.visibility == "friends") {
        // INFO: friends, like public, needs review before players see it.
        if (shown.status != "published") return false;
        const auto owner = db_.QueryOne("SELECT username FROM users WHERE id = ?;",
                                        {mod.owner_user_id});
        if (!owner || !owner.value()) return false;
        if (!IsFriend(viewer.username, owner.value()->Get<std::string>("username"))) {
            return false;
        }
    } else {
        return false;
    }
    return true;
}

bool WorkshopStore::IsOfficial(std::string_view mod_id) const {
    return official_ids_.contains(std::string(mod_id));
}

bool WorkshopStore::IsOfficialBundleId(std::string_view bundle_mod_id) const {
    const std::size_t colon = bundle_mod_id.find(':');
    const std::string_view local = colon == std::string_view::npos
        ? bundle_mod_id
        : bundle_mod_id.substr(colon + 1);
    return !local.empty() && official_ids_.contains(std::string(local));
}

bool WorkshopStore::HasAccess(int user_id, std::string_view mod_id) {
    auto row = db_.QueryOne(
        "SELECT 1 FROM workshop_access WHERE mod_id = ? AND user_id = ?;",
        {std::string(mod_id), user_id});
    return row && row.value().has_value();
}

bool WorkshopStore::IsFriend(const std::string& user_a, const std::string& user_b) {
    if (user_a.empty() || user_b.empty() || user_a == user_b) return false;
    auto row = db_.QueryOne(
        "SELECT 1 FROM friends WHERE status = 'accepted' AND "
        "((user_a = ? AND user_b = ?) OR (user_a = ? AND user_b = ?));",
        {user_a, user_b, user_b, user_a});
    return row && row.value().has_value();
}

}  // namespace workshop
