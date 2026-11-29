#pragma once
#include <common/ws.hpp>
#include <App.h>
#include <action_router.hpp>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <websocket_context.hpp>
#include <webserver.hpp>

namespace match::modload {
struct StagedSet;
}  // namespace match::modload

/**
 * @file lobby.hpp
 * @brief Defines the base data structures for representing the lobbies.
 * * Decouples the pure data state (settings, members, identifiers)
 * from the management logic that resides in the LobbyController.
 */

namespace match {
    namespace server {
        class MatchSession;
    }
}

/**
 * @enum BotTakeoverMode
 * @brief Behaviour mode when a bot takes over or is replaced.
 */
enum class BotTakeoverMode {
    kPlayInstantly,     /**< The bot plays instantly as soon as it is its turn. */
    kWaitUntilTurnEnd   /**< The bot waits for the turn timer to expire before playing. */
};

NLOHMANN_JSON_SERIALIZE_ENUM(BotTakeoverMode, {
    {BotTakeoverMode::kPlayInstantly, 0},
    {BotTakeoverMode::kWaitUntilTurnEnd, 1}
})

/**
 * @struct LobbySettings
 * @brief Contains the detailed configuration and rules of a specific lobby.
 * These settings are JSON-serializable to be transmitted to the clients.
 */
struct LobbySettings {
    /**< Indicates whether the lobby appears in the public list. */
    bool is_public = false;
    /**< When false, match is excluded from leaderboard stats. */
    bool ranked = true;
    bool creative = false;
    /**< Dev-only Creative scene file name, applied at match start. */
    std::string scene;
    int turn_time_limit_ms = 15'000;        /**< Time limit for a turn (in milliseconds). */
    std::vector<std::string> active_mods;   /**< Optional mods or rules active for the match. */
    /**< If true, a player quitting destroys the saved match. */
    bool quit_deletes_match = false;

    /**< Maximum humans+bots this specific lobby accepts, clamped by
     * Sanitize() to [2, absolute ceiling]. Default 4 preserves the
     * pre-overhaul behaviour for lobbies that never touch this field. */
    int max_players = 4;

    int bot_count = 0;                      /**< Number of initial bots in the lobby. */
    BotTakeoverMode bot_mode = BotTakeoverMode::kWaitUntilTurnEnd; /**< Play mode of the bots. */

    /**< If true, a new human player can replace a bot mid-match. */
    bool allow_bot_takeover = true;
    /**< If true, a player who leaves is replaced by a bot instead of stopping the game. */
    bool allow_bot_replacement = true;

    /**
     * @brief Total card count in the selected deck snapshot.
     *
     * The snapshot's `cards` object is the authoritative multiset the match
     * will deal, so this counts it directly. That includes every colour a
     * loaded mod contributes (the fifth-colour deck is 133, not the old
     * four-colour 108). An empty or freestyle lobby reports 0 and leaves the
     * deal unclamped.
     */
    int DeckSize() const {
        if (!deck.is_object()) return 0;
        const auto cards = deck.find("cards");
        if (cards == deck.end() || !cards->is_object()) return 0;
        int total = 0;
        for (auto card = cards->begin(); card != cards->end(); ++card) {
            if (card.value().is_number_integer()) {
                total += card.value().get<int>();
            }
        }
        return total;
    }

    /**< Game mode: "standard" or "race". */
    std::string mode = "standard";
    /**< Race mode: percent of seated players that must finish (5..95, step 5). */
    int race_percent = contract::kRacePercentDefault;

    /**
     * @brief Resolves the number of finishers that ends a race match.
     * @param seats Seated player count at match start.
     * @return ceil(race_percent * seats / 100) clamped to [1, seats - 1].
     */
    int RaceTarget(int seats) const;

    /**< Selected deck snapshot: the mod list, card multiset and
     * typed settings bag as one object, matching the `decks/*.json` shape
     * (`id`, `name`, `namespace`, `mods`, `cards`, `settings`). An empty
     * object means the lobby is freestyle (no deck selected). Selecting a
     * deck loads all three atomically, and its `settings` bag carries every
     * deck-tuning value (the former `count_*` scalars included). */
    nlohmann::json deck = nlohmann::json::object();

    /**
     * @brief The saved deck the current configuration came from, if any.
     *
     * Set when the host selects a saved deck and null for an inline
     * configuration (design D8). Any inline change that alters `deck` or
     * `active_mods` clears it. Saving the lobby records it as the copy source.
     */
    std::optional<int> saved_deck_uid;

    /**
     * @brief Clamps numeric fields into contract bounds and deduplicates
     * entries from active_mods in place (order-preserving; unknown mod names
     * are left for the mod loader to ignore).
     * @param max_players_ceiling Absolute upper bound to clamp max_players
     * against (env-driven ABSOLUTE_MAX_LOBBY_MEMBERS at the caller), defaults
     * to the compile-time contract::kMaxLobbyMembers for callers (tests,
     * Lobby::Create's default arg) that don't need the runtime override.
     */
    void Sanitize(int max_players_ceiling = contract::kMaxLobbyMembers);

    // True when the selected deck can deal every seat and leave a drawable
    // card. An empty freestyle deck is left to assembly.
    bool CanDeal() const;
};

/**
 * @brief Serializes every lobby setting to the wire shape.
 *
 * `saved_deck_uid` is the one nullable field: it is `null` for an inline
 * configuration and an integer when a saved deck is the source. The macro
 * form cannot carry a `std::optional`, so the pair is written out. A missing
 * key in `from_json` keeps the struct default, matching the macro's
 * `WITH_DEFAULT` behaviour.
 */
inline void to_json(nlohmann::json& j, const LobbySettings& s) {
    j = nlohmann::json{
        {"turn_time_limit_ms", s.turn_time_limit_ms},
        {"active_mods", s.active_mods},
        {"bot_count", s.bot_count},
        {"bot_mode", s.bot_mode},
        {"allow_bot_takeover", s.allow_bot_takeover},
        {"allow_bot_replacement", s.allow_bot_replacement},
        {"quit_deletes_match", s.quit_deletes_match},
        {"is_public", s.is_public},
        {"max_players", s.max_players},
        {"ranked", s.ranked},
        {"creative", s.creative},
        {"scene", s.scene},
        {"mode", s.mode},
        {"race_percent", s.race_percent},
        {"deck", s.deck}
    };
    j["saved_deck_uid"] = s.saved_deck_uid.has_value()
                              ? nlohmann::json(*s.saved_deck_uid)
                              : nlohmann::json(nullptr);
}

inline void from_json(const nlohmann::json& j, LobbySettings& s) {
    if (!j.is_object()) {
        throw nlohmann::json::type_error::create(
            302, "LobbySettings must be a JSON object", &j);
    }
    auto read = [&j](const char* key, auto& out) {
        const auto it = j.find(key);
        if (it != j.end() && !it->is_null()) it->get_to(out);
    };
    read("turn_time_limit_ms", s.turn_time_limit_ms);
    read("active_mods", s.active_mods);
    read("bot_count", s.bot_count);
    read("bot_mode", s.bot_mode);
    read("allow_bot_takeover", s.allow_bot_takeover);
    read("allow_bot_replacement", s.allow_bot_replacement);
    read("quit_deletes_match", s.quit_deletes_match);
    read("is_public", s.is_public);
    read("max_players", s.max_players);
    read("ranked", s.ranked);
    read("creative", s.creative);
    read("scene", s.scene);
    read("mode", s.mode);
    read("race_percent", s.race_percent);
    read("deck", s.deck);
    if (const auto it = j.find("saved_deck_uid"); it != j.end()) {
        if (it->is_null()) {
            s.saved_deck_uid.reset();
        } else if (it->is_number_integer()) {
            s.saved_deck_uid = it->get<int>();
        }
    }
}

/**
 * @struct LobbyMember
 * @brief Represents a single participant within a lobby.
 */
struct LobbyMember {
    std::string     username;      /**< Username of the member. */
    /**< Pointer to the uWS socket. nullptr if the user is temporarily disconnected. */
    AppWebSocket* socket;
    /**< Connection state (true = online, false = offline in grace period). */
    bool            is_connected;
    bool            is_bot;        /**< True if this "member" is controlled by the AI. */
    /**< Stable per-member identity slot, assigned once via Lobby::NextFreeSeat() at
     * join time (lowest currently-unused index). Never recomputed from this
     * member's position in the `members` vector, so it survives other members
     * leaving/joining. Drives the player's color/seat identity on the client. */
    int             seat_index;

    /**< Whether this member has marked themselves ready to start. Bots are
     * always treated as ready by the caller (see LobbyController's start-gate
     * check), this field itself defaults false for them like everyone else. */
    bool is_ready = false;

    /**< True if this member is currently spectating rather than an active player. */
    bool is_spectator = false;

    /**< True if this member has streamer/privacy mode enabled (hand hidden from spectators). */
    bool privacy_mode = false;

    /**< Public avatar loadout (spec 1D), null for bots. Resolved once when the
     *  member joins: the saved account row, or the default look when none is
     *  saved; a guest gets the stable per-session look. Never re-read on a
     *  broadcast, so a running match keeps the look it started with. */
    nlohmann::json loadout = nullptr;

    /**< Username of the player this spectator is currently watching, or empty
     *  when the spectator has made no explicit choice (the server then
     *  attributes them to whoever's turn it is). Only meaningful while
     *  is_spectator is true; ignored for active players. Drives the per-player
     *  spectator count in the match state. */
    std::string viewed_username;

    /**< Timestamp of the last disconnection (for the eviction timer). */
    std::chrono::steady_clock::time_point disconnected_at{};

    LobbyMember(std::string u, AppWebSocket* s, bool c, bool b, int seat = -1,
                bool spectator = false, bool privacy = false)
        : username(std::move(u)), socket(s), is_connected(c), is_bot(b), seat_index(seat),
          is_spectator(spectator), privacy_mode(privacy) {}
};

/**
 * @enum MemberRemovalOutcome
 * @brief Describes how an in-progress match, if any, was affected by a member removal.
 */
enum class MemberRemovalOutcome {
    kMatchUnaffected,        /**< No match in progress, or match unaffected by this removal. */
    kMatchAborted,           /**< quit_deletes_match path: match was torn down. */
    kPlayerReplacedByBot,    /**< allow_bot_replacement path. */
    kPlayerDroppedFromEngine /**< Neither of the above: member erased, engine seat kept. */
};

/**
 * @struct MemberRemovalResult
 * @brief Outcome of a Lobby::RemoveMember call, for the caller to react to.
 */
struct MemberRemovalResult {
    bool found = false;          /**< False if the member wasn't in lobby.members at all. */
    /**< True if the member had a live socket at time of removal. */
    bool was_connected = false;
    /**< The member's socket pointer at time of removal, or nullptr. */
    AppWebSocket* socket = nullptr;
    /**< How an in-progress match, if any, was affected. */
    MemberRemovalOutcome match_outcome = MemberRemovalOutcome::kMatchUnaffected;
    /**< The username removed/replaced (meaningful only if a match was affected). */
    std::string old_username;
    /**< Only set when match_outcome == kPlayerReplacedByBot. */
    std::string new_bot_name;
    /**< Meaningful only for kPlayerReplacedByBot or kPlayerDroppedFromEngine. */
    bool was_their_turn = false;
};

/**
 * @enum JoinOutcome
 * @brief Describes which path Lobby::AddOrHijack took to admit a new member.
 */
enum class JoinOutcome {
    kHijackedBot,          /**< An existing bot member was replaced by the joiner. */
    kJoinedEmptySlot,      /**< The joiner filled a free member slot. */
    kJoinedAsSpectator,    /**< The joiner joined an ongoing match as a spectator. */
    kLobbyFull             /**< Neither path was available; the lobby is at capacity. */
};

/**
 * @struct JoinResult
 * @brief Outcome of a Lobby::AddOrHijack call, for the caller to react to.
 */
struct JoinResult {
    JoinOutcome outcome;
    /**< Only set when outcome == kHijackedBot. */
    std::string old_bot_name;
};

/**
 * @struct Lobby
 * @brief Aggregates the entire structural state of a game room.
 */
struct Lobby {
    uint32_t                 id;            /**< Unique internal numeric identifier of the lobby. */
    std::string              invite_code;   /**< 6-character alphanumeric invite code. */
    /**< Username of the current creator/host of the lobby. */
    std::string              host;
    std::vector<LobbyMember> members;       /**< List of participants (Humans and Bots). */
    /**< Textual name of the lobby (for display in the list). */
    std::string              name;
    LobbySettings            settings;      /**< Current settings of the match in this lobby. */

    /**
     * @brief Staged mod set this lobby enables, held for its whole life.
     *
     * Declared before `session` so the session (and any asset request during
     * the match) cannot outlive the staged folders. A path is valid only
     * while a lease is held.
     */
    std::shared_ptr<const match::modload::StagedSet> staging;

    /**
     * @brief The new-engine match session.
     * Null while the lobby is waiting or when assembly failed; a populated
     * session means a match is in progress and is the sole match owner.
     */
    std::unique_ptr<match::server::MatchSession> session;

    /**
     * @brief Persistence id assigned when the match starts (`match_...`).
     * The new engine carries no match id of its own, so the lobby keeps it
     * for `SaveMatchStateToDB` / saved-match rows.
     */
    std::string match_id;

    /** @brief Default-constructs an empty, waiting lobby (out-of-line). */
    Lobby();
    Lobby(Lobby&&) noexcept;
    Lobby& operator=(Lobby&&) noexcept;
    /**
     * @brief Out-of-line destructor.
     * The `unique_ptr` member above holds an incomplete type in this header,
     * so destruction is instantiated in src/common/lobby.cpp where
     * `match::server::MatchSession` is complete.
     */
    ~Lobby();

    /**
     * @brief Raises settings.max_players so it never drops below the seated
     * members, then never exceeds the contract ceiling.
     * Call after a host edit so a seat count can never evict a seated member.
     */
    void ClampSeatCountToMembers();

    /**
     * @brief Lowers settings.bot_count so humans plus bots fit within
     * settings.max_players, always leaving at least one human seat.
     * Call after max_players changes so the setting never exceeds capacity.
     */
    void ClampBotCountToCapacity();

    /**
     * @brief Re-evaluates settings.bot_count, adding or purging bot members
     * until the bot count matches (clamped to the lobby capacity). No-op
     * while a match is in progress.
     * @param rng Shared RNG used to pick unique bot display names.
     */
    void SyncBots(std::mt19937& rng);

    /**
     * @brief Finds a member by username, or nullptr if not found.
     */
    LobbyMember* FindMember(const std::string& username) {
        auto it = std::ranges::find(members, username, &LobbyMember::username);
        return it != members.end() ? &(*it) : nullptr;
    }

    const LobbyMember* FindMember(const std::string& username) const {
        auto it = std::ranges::find(members, username, &LobbyMember::username);
        return it != members.end() ? &(*it) : nullptr;
    }

    /**
     * @brief Picks a random bot display name not already taken in the lobby.
     * Falls back to a sequential "Bot_N" name if every reserved name is taken.
     * @param rng Shared RNG used for the random pick.
     * @return std::string An available bot display name.
     */
    std::string PickBotName(std::mt19937& rng) const;

    /**
     * @brief Returns the lowest seat index in [0, contract::kMaxLobbyMembers) not
     * currently held by any member, for first-come-first-served, gap-filling
     * seat assignment (a freed seat is reused before any higher index is handed
     * out). Pure lookup: does not mutate `members`.
     * @return int The lowest free seat index.
     */
    int NextFreeSeat() const;

    /**
     * @brief Generates a cryptographically random alphanumeric token, used both
     * for lobby invite codes and match identifiers.
     * @return std::string Random alphanumeric token.
     */
    static std::string GenerateInviteCode();

    /**
     * @brief Removes a member from the lobby, applying departure policy: if a
     * match is in progress, either flags it for abort, keeps the member as a
     * bot, or erases the member while leaving the engine seat seated, per
     * settings.quit_deletes_match / settings.allow_bot_replacement (the engine
     * has no mid-game removal; the turn timeout + bot policy drive a seat
     * whose member left). Always erases the member from `members` except on
     * kPlayerReplacedByBot. On the kMatchAborted outcome, `session` is
     * deliberately left intact so the caller can persist its state before
     * tearing it down, the caller must reset `session` itself after saving.
     * @param username Username of the member to remove.
     * @param rng Shared RNG (retained for API parity; unused on the
     * match-in-progress paths).
     * @return MemberRemovalResult describing what happened, for the caller to
     * react to (broadcasting, persistence, callbacks), this method does not
     * touch sockets, the database, or controller-level callback lists.
     */
    MemberRemovalResult RemoveMember(const std::string& username, std::mt19937& rng);

    /**
     * @brief True when a human seat must not be paid as a finisher: the
     * session recorded it as quit, it is no longer a member, it is a
     * spectator, or it is disconnected now (the match end).
     * @param username Engine username of the seat.
     */
    bool QuitBeforeEnd(const std::string& username) const;

    /**
     * @brief Promotes the first connected non-bot member to host. No-op if no
     * such member exists.
     * @return true if a new host was promoted, false if no eligible member was found.
     */
    bool PromoteNextHost();

    /**
     * @brief Adds a user to the lobby: hijacks a bot slot if
     * allow_bot_takeover is set and a bot member exists, otherwise fills an
     * empty slot if under capacity, otherwise reports the lobby as full.
     * @param username Username of the joining player.
     * @param socket Their websocket connection.
     * @return JoinResult describing which path was taken.
     */
    JoinResult AddOrHijack(const std::string& username, AppWebSocket* socket);

    /**
     * @brief Builds a fully-populated, sanitized Lobby with a unique invite code,
     * retrying code generation up to 10 times on collision.
     * @param id Numeric lobby id, already allocated by the caller.
     * @param host Username of the creating host; also added as the first member.
     * @param host_socket Websocket of the creating host, assigned to their member entry.
     * @param is_public Whether the lobby appears in the public list.
     * @param name Display name of the lobby.
     * @param turn_time_limit_ms Initial turn time limit, before Sanitize() clamps it.
     * @param code_taken Predicate returning true if a candidate invite code is
     * already registered elsewhere (queries the caller's own registry, e.g.
     * LobbyController::code_to_id_).
     * @param max_players_ceiling Absolute ceiling forwarded to
     * settings.Sanitize(), defaults to the compile-time
     * contract::kMaxLobbyMembers for callers that don't need the runtime
     * ABSOLUTE_MAX_LOBBY_MEMBERS override.
     * @return The populated Lobby, ready to be inserted into the caller's registry.
     * @throws std::runtime_error if no unique code could be generated in 10 attempts,
     * matching the previous LobbyController::HandleCreate behavior exactly.
     */
    static Lobby Create(uint32_t id, const std::string& host, AppWebSocket* host_socket,
                         bool is_public, const std::string& name, int turn_time_limit_ms,
                         const std::function<bool(const std::string&)>& code_taken,
                         int max_players_ceiling = contract::kMaxLobbyMembers);

    /**
     * @brief Scans for disconnected, non-bot members whose grace period has
     * expired as of `now`. Read-only: does not remove members or touch match
     * state, leaving eviction and its side effects to the caller.
     * @param now Reference timestamp to measure elapsed disconnect time against.
     * @param grace_ms Grace period in milliseconds before a disconnected
     * member is considered expired.
     * @return std::vector<std::string> Usernames of expired members.
     */
    std::vector<std::string> CollectExpiredDisconnects(
        std::chrono::steady_clock::time_point now, int64_t grace_ms) const;
};
