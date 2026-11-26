/**
 * @file lobby_controller.cpp
 * @brief Implementation of the LobbyController class managing websocket signaling and session lifecycles for game rooms.
 */

#include "common/lobby.hpp"
#include "websocket_context.hpp"
#include <WebSocketProtocol.h>
#include <controllers/lobby_controller.hpp>
#include <avatar/rules.hpp>
#include <common/mod_access.hpp>
#include <common/env.hpp>
#include <common/ws.hpp>
#include <common/payloads.hpp>
#include <database.hpp>
#include <decks/deck_service.hpp>
#include <match/modload/base_mod.hpp>
#include <match/modload/setting_range.hpp>
#include <match/modload/mod_loader.hpp>
#include <match/modload/asset_index.hpp>
#include <match/modload/semantic_validator.hpp>
#include <match/view/defs_builder.hpp>
#include <match/engine/match_assembler.hpp>
#include <match/server/match_session.hpp>
#include <match/server/stats_gate.hpp>
#include <economy/payout.hpp>
#include <economy/economy_service.hpp>
#include <services/auth_service.hpp>
#include <services/stats_service.hpp>
#include <logger.hpp>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace std::chrono;

namespace {

/**
 * @brief True when a deck snapshot declares a non-empty card multiset.
 * @param deck Snapshot in the `LobbySettings.deck` shape.
 */
bool DeckSnapshotHasCards(const json& deck) {
    const auto it = deck.find("cards");
    return it != deck.end() && it->is_object() && !it->empty();
}

constexpr char kDealRefusal[] =
    "the deck cannot deal to every seat and leave a draw";

/**
 * @brief Converts a `LobbySettings.deck` snapshot into a `DeckDef`.
 *
 * The snapshot is written by `ApplyDeckSnapshot` and mirrors the
 * `decks/*.json` shape (`id`, `name`, `namespace`, `mods`, `cards`,
 * `settings`). Full ids are rebuilt as `namespace:id` so assembly can match
 * the kinds declared by the loaded mods.
 *
 * @param deck Snapshot in the `LobbySettings.deck` shape.
 * @return DeckDef The equivalent deck definition.
 */
match::modload::DeckDef DeckDefFromSnapshot(const json& deck) {
    match::modload::DeckDef def;
    def.raw = deck;
    def.id = deck.value("id", "");
    def.name = deck.value("name", "");
    def.namespace_id = deck.value("namespace", "");
    def.deck_id = def.namespace_id.empty()
                      ? def.id
                      : def.namespace_id + ":" + def.id;

    const auto mods = deck.find("mods");
    if (mods != deck.end() && mods->is_array()) {
        for (const auto& mod : *mods) {
            if (mod.is_string()) def.mods.push_back(mod.get<std::string>());
        }
    }

    const auto cards = deck.find("cards");
    if (cards != deck.end() && cards->is_object()) {
        for (auto card = cards->begin(); card != cards->end(); ++card) {
            if (card.value().is_number_integer()) {
                def.cards.emplace_back(card.key(),
                                       card.value().get<int>());
            }
        }
    }

    const auto settings = deck.find("settings");
    if (settings != deck.end() && settings->is_object()) {
        def.settings = *settings;
    }
    const auto deal = deck.find("deal");
    if (deal != deck.end() && deal->is_object()) def.deal = *deal;
    return def;
}

/**
 * @brief Expands the freestyle data deck from the deck settings bag.
 *
 * Freestyle lobbies carry no card snapshot, so `uni:classic` is expanded from
 * the loaded mods. The base mod's declared defaults seed the tuning values and
 * any entries in the snapshot's `settings` bag override them, so nothing is
 * hard-coded here. The base mod is seeded by the expansion; the lobby's
 * toggled `active_mods` are appended by the caller.
 *
 * @param mods     Loaded mods whose card schema expands the deck.
 * @param settings Lobby settings holding the deck snapshot / settings bag.
 * @param error    Receives the first diagnostic when the expansion fails.
 * @return DeckDef The expanded deck, or an empty deck with `error` set.
 */
match::modload::DeckDef ExpandFreestyleDeck(
    const std::vector<match::modload::LoadedMod>& mods,
    const LobbySettings& settings, std::string& error) {
    std::map<std::string, std::int64_t> counts;
    for (const match::modload::LoadedMod& mod : mods) {
        if (!match::modload::IsBaseModId(mod.manifest.id)) continue;
        counts = match::modload::DefaultSettings(mod);
        break;
    }
    const auto bag = settings.deck.find("settings");
    if (bag != settings.deck.end() && bag->is_object()) {
        for (auto entry = bag->begin(); entry != bag->end(); ++entry) {
            if (entry.value().is_number_integer()) {
                counts[entry.key()] = entry.value().get<std::int64_t>();
            }
        }
    }
    return match::modload::ExpandDeckDef(mods, "uni:classic", {"uni"}, counts,
                                         error);
}

/** @brief `ids` joined for one error detail, in stable order. */
std::string JoinIds(const std::vector<std::string>& ids) {
    std::string joined;
    for (const std::string& id : ids) {
        if (!joined.empty()) joined += ", ";
        joined += id;
    }
    return joined;
}

/**
 * @brief True when `mods` holds a mod that `mod_id` names.
 */
bool HasLoadedMod(const std::vector<match::modload::LoadedMod>& mods,
                  const std::string& mod_id) {
    return std::ranges::any_of(
        mods, [&mod_id](const match::modload::LoadedMod& mod) {
            return mod.manifest.id == mod_id;
        });
}

/**
 * @brief Appends the lobby's toggled rule mods to a resolved deck.
 *
 * Rule toggles live in `active_mods` and are independent of the deck snapshot,
 * so they are merged onto whichever deck was resolved. The base mod skips the
 * list, and a mod already present is not added twice.
 *
 * @param def      Deck to extend (mutated in place).
 * @param settings Lobby settings holding `active_mods`.
 */
void AppendActiveMods(match::modload::DeckDef& def,
                      const LobbySettings& settings) {
    for (const std::string& mod : settings.active_mods) {
        if (match::modload::IsBaseModId(mod)) continue;
        if (std::ranges::find(def.mods, mod) == def.mods.end()) {
            def.mods.push_back(mod);
        }
    }
}

/**
 * @brief The mod ids a match start has to stage, before any deck expansion.
 *
 * A freestyle deck expands from the base mod only, and a frozen deck carries
 * its own mod list, so `active_mods` plus the snapshot list is a superset of
 * every id the resolved deck can name.
 */
std::vector<std::string> RequiredModIds(const LobbySettings& settings) {
    std::vector<std::string> ids;
    ids.emplace_back(match::modload::kBaseModId);
    ids.insert(ids.end(), settings.active_mods.begin(),
               settings.active_mods.end());
    const auto deck_mods = settings.deck.find("mods");
    if (deck_mods != settings.deck.end() && deck_mods->is_array()) {
        for (const auto& value : *deck_mods) {
            if (value.is_string()) ids.push_back(value.get<std::string>());
        }
    }
    std::ranges::sort(ids);
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

/**
 * @brief Resolves the deck definition a lobby's settings describe.
 *
 * Mirrors `HandleStartGame`'s selection (deck snapshot when present, else the
 * expanded freestyle deck). The match-end path resolves against the current
 * mods scan, so a mods tree changed mid-match can differ from what the match
 * was assembled from; the stats gate then fails closed.
 *
 * @param mods     Loaded mods available to expand a freestyle deck.
 * @param settings Lobby settings to resolve.
 * @return DeckDef The resolved deck definition, always carrying a mod list.
 */
match::modload::DeckDef ResolveMatchDeck(
    const std::vector<match::modload::LoadedMod>& mods,
    const LobbySettings& settings) {
    std::string error;
    match::modload::DeckDef def =
        DeckSnapshotHasCards(settings.deck)
            ? DeckDefFromSnapshot(settings.deck)
            : ExpandFreestyleDeck(mods, settings, error);
    if (!error.empty()) {
        Logger::Warn("[Lobby] Match deck expansion failed: ", error);
    }
    if (def.mods.empty()) def.mods.push_back("uni");
    AppendActiveMods(def, settings);
    return def;
}

/**
 * @brief Reads and validates the opaque `overrides` field of an inline deck.
 *
 * The generated payload struct cannot carry it (an open object maps to an
 * empty struct), so the raw message is the only source. Only the two keys
 * `Resolve` accepts are allowed and each one must be an object, so a malformed
 * shape is rejected here instead of reaching the service as an empty bag.
 *
 * @param message Raw inbound message.
 * @return The overrides object, or nullopt when the shape is invalid.
 */
std::optional<json> RawDeckOverrides(const json& message) {
    const auto it = message.find("overrides");
    if (it == message.end() || !it->is_object()) return std::nullopt;
    for (auto entry = it->begin(); entry != it->end(); ++entry) {
        if (entry.key() != "cards" && entry.key() != "settings") {
            return std::nullopt;
        }
        if (!entry.value().is_object()) return std::nullopt;
    }
    return *it;
}

}  // namespace

/**
 * @brief Constructs the LobbyController instance and establishes central inbound routing maps.
 * @param router    WebSocket action router.
 * @param broadcast Transport layer for sends/publishes.
 * @param timers    Timer service for the eviction clock.
 */
LobbyController::LobbyController(IActionRouter& router, IBroadcaster& broadcast,
                                  ITimerService& timers,
                                  PresenceRegistry& presence,
                                  HttpRouter* http_router,
                                  std::string mods_root)
    : action_router_(router), broadcaster_(broadcast), timer_service_(timers),
      presence_(presence),
      mods_root_(mods_root.empty() ? Env::Get("UNI_MODS_DIR", "mods")
                                   : std::move(mods_root)) {
    reconnect_grace_ms_ = std::max(1000, Env::GetInt("RECONNECT_GRACE_MS", 120'000));
    absolute_max_lobby_members_ = std::clamp(
        Env::GetInt("ABSOLUTE_MAX_LOBBY_MEMBERS", contract::kMaxLobbyMembers),
        2, contract::kMaxLobbyMembers);

    if (http_router != nullptr) {
        // INFO: Public catalog endpoint: deck files are content, not user
        //       data, so no auth token is required (mirrors the public
        //       leaderboard endpoint).
        http_router->Get("/api/decks", [this](AppResponse* res, AppRequest*) {
            HandleListDecks(res);
        });
        // INFO: author-facing verification log: every mod folder's
        //       report, including the ones that failed to load.
        http_router->Get("/api/mods", [this](AppResponse* res, AppRequest*) {
            HandleListMods(res);
        });
        // INFO: mod asset serving: resolved through the in-memory
        //       index by id + content hash; no path ever reaches the client.
        http_router->Get(
            "/assets/:mod/:bundle/:slot/:tier/:hash",
            [this](AppResponse* res, AppRequest* req) {
                HandleAsset(res, req);
            });
    }

    action_router_.On(ws::ClientAction::kLobbyCreate, [this](WsContext ctx, const json& msg) {
        HandleCreate(ctx, msg);
        return true;
    });

    action_router_.On(ws::ClientAction::kLobbyJoin, [this](WsContext ctx, const json& msg) {
        HandleJoin(ctx, msg);
        return true;
    });

    action_router_.On(ws::ClientAction::kLobbyQuickJoin,
                      [this](WsContext context, const nlohmann::json& message) {
        HandleQuickJoin(context, message);
        return true;
    });

    action_router_.On(ws::ClientAction::kLobbyRejoin, [this](WsContext ctx, const json& msg) {
        HandleRejoin(ctx, msg);
        return true;
    });

    action_router_.On(ws::ClientAction::kLobbyLeave, [this](WsContext ctx, const json& msg) {
        HandleLeave(ctx, msg);
        return true;
    });

    action_router_.On(ws::ClientAction::kLobbyList, [this](WsContext ctx, const json& msg) {
        HandleList(ctx, msg);
        return true;
    });

    action_router_.On(ws::ClientAction::kMetadataRequest, [this](WsContext ctx, const json& msg) {
        HandleGetMetadata(ctx, msg);
        return true;
    });

    action_router_.On(ws::ClientAction::kLobbyKick, [this](WsContext ctx, const json& msg) {
        HandleKick(ctx, msg);
        return true;
    });

    action_router_.On(ws::ClientAction::kLobbyPromote, [this](WsContext ctx, const json& msg) {
        HandlePromote(ctx, msg);
        return true;
    });

    action_router_.On(ws::ClientAction::kLobbyUpdateSettings,
                      [this](WsContext ctx, const json& msg) {
        HandleUpdateSettings(ctx, msg);
        return true;
    });

    action_router_.On(ws::ClientAction::kLobbySelectDeck,
                      [this](WsContext ctx, const json& msg) {
        HandleSelectDeck(ctx, msg);
        return true;
    });

    action_router_.On(ws::ClientAction::kLobbyApplyDeck,
                      [this](WsContext ctx, const json& msg) {
        HandleApplyDeck(ctx, msg);
        return true;
    });

    action_router_.On(ws::ClientAction::kLobbyClearDeck,
                      [this](WsContext ctx, const json& msg) {
        HandleClearDeck(ctx, msg);
        return true;
    });

    action_router_.On(ws::ClientAction::kLobbySaveDeck,
                      [this](WsContext ctx, const json& msg) {
        HandleSaveDeck(ctx, msg);
        return true;
    });

    action_router_.On(ws::ClientAction::kLobbyStartMatch,
                      [this](WsContext context, const nlohmann::json& message) {
        HandleStartGame(context, message);
        return true;
    });

    action_router_.On(ws::ClientAction::kLobbyToggleReady,
                      [this](WsContext context, const nlohmann::json& message) {
        HandleToggleReady(context, message);
        return true;
    });

    action_router_.On(ws::ClientAction::kUserUpdatePrivacy,
                      [this](WsContext context, const nlohmann::json& message) {
        HandleUserUpdatePrivacy(context, message);
        return true;
    });

    timer_service_.Schedule("lobby_eviction", 1000, true, [this] {
        auto  now  = steady_clock::now();

        std::vector<std::pair<uint32_t, std::string>> to_evict;

        for (const auto& [id, lobby] : lobbies_) {
            for (const auto& username : lobby.CollectExpiredDisconnects(now, reconnect_grace_ms_))
                to_evict.push_back({id, username});
        }

        std::set<uint32_t> lobbies_to_update;

        for (const auto& [id, username] : to_evict) {
            Logger::Log("[Lobby] Grace expired. Evicting ", username, " from lobby ", id);

            bool lobby_survived = RemoveMember(id, username, false, "");

            if (lobby_survived) {
                auto it = lobbies_.find(id);
                if (it == lobbies_.end()) continue;
                Lobby& lobby = it->second;

                if (lobby.host == username) {
                    if (lobby.PromoteNextHost()) {
                        Logger::Log("[Lobby] Host auto-passed to ", lobby.host, " in lobby ", id);
                        SyncDirectorWithHost(lobby, username);
                    }
                }

                lobby.SyncBots(rng_);
                lobbies_to_update.insert(id);
            } else {
                lobbies_to_update.erase(id);
            }
        }

        for (uint32_t id : lobbies_to_update) {
            auto it = lobbies_.find(id);
            if (it != lobbies_.end()) BroadcastUpdate(it->second);
        }
    });

    Logger::Info("[Lobby] Registered, grace window: " +
                 std::to_string(reconnect_grace_ms_ / 1000) + "s");
}

/**
 * @brief Destructor. The eviction timer is owned by the ITimerService and
 *        cancelled by its destructor, nothing to clean up here.
 */
LobbyController::~LobbyController() {}

std::size_t LobbyController::ActiveMatchCount() const {
    return static_cast<std::size_t>(std::ranges::count_if(lobbies_, [](const auto& entry) {
        const Lobby& lobby = entry.second;
        return lobby.session && !lobby.session->Engine().IsMatchOver();
    }));
}

/**
 * @brief Commits the structured snapshot of an ongoing match to the SQLite storage layer.
 * @param lobby Reference to the target active lobby containing the current game match.
 */
void LobbyController::SaveMatchStateToDB(Lobby& lobby) {
    if (!lobby.session || lobby.session->Engine().IsMatchOver()) return;

    json saved_state = lobby.session->Engine().ExportState();
    std::string json_payload = saved_state.dump();
    std::string match_id = lobby.match_id;
    if (match_id.empty()) return;

    try {
        auto& db = Database::Get();
        if (!db.IsOpen()) return;

        auto fut1 = db.RunInTxn([&](Database& db) -> VoidResult {
        auto res_upsert = db.Exec(R"(
            INSERT INTO saved_matches (id, state_json) VALUES (?, ?)
            ON CONFLICT(id) DO UPDATE SET
                state_json = excluded.state_json,
                saved_at = CURRENT_TIMESTAMP,
                expires_at = datetime('now', '+1 day')
        )", {match_id, json_payload});

        if (!res_upsert) {
            throw std::runtime_error("Upsert saved_matches failed: " + res_upsert.error().message);
        }

        auto res_del = db.Exec("DELETE FROM saved_match_participants WHERE match_id = ?",
                               {match_id});
        if (!res_del) {
            throw std::runtime_error("Delete participants failed: " + res_del.error().message);
        }

        for (const auto& member : lobby.members) {
            if (!member.is_bot) {
                auto res_insert = db.Exec(
                    "INSERT INTO saved_match_participants (match_id, username) VALUES (?, ?)",
                    {match_id, member.username});
                if (!res_insert) {
                    throw std::runtime_error("Insert participant failed for " + member.username +
                                             ": " + res_insert.error().message);
                }
            }
        }

        return {};
        });
        fut1.get();
        Logger::Info("[Lobby] Safely upserted match state to DB: ", match_id);
    } catch (const std::exception& e) {
        Logger::Error("[Lobby DB Error] Failed to save state: ", e.what());
    }
}

/**
 * @brief Persists a completed match's rows for the new engine.
 *
 * Restores the pre-swap `RecordMatchCompleted` SQL shape: one `matches` row
 * (winner), one `match_participants` row per engine player, and per-human
 * `match_history` ledger rows carrying the finish placement. The per-player
 * `player_stats` aggregate is updated ONLY when the gate accepts the
 * lobby's mod set / deck kind multiset; the match rows are always written.
 *
 * @param lobby  Lobby whose live session just finished.
 * @param winner Winning username.
 */
void LobbyController::RecordMatchResult(Lobby& lobby,
                                        const std::string& winner) {
    if (!lobby.session) return;

    auto& db = Database::Get();
    if (!db.IsOpen()) return;

    // INFO: Gate only the player_stats aggregate; match rows and
    //       ledger placements are recorded for every match. A lobby that
    //       staged its mods reads that set back; otherwise the cached scan is
    //       the only mod list available on this path, and an unreadable root
    //       leaves the freestyle expansion empty, so the gate fails closed
    //       without dropping the rows.
    std::shared_ptr<const ModsSnapshot> snapshot;
    const match::modload::LoadResult* match_mods = nullptr;
    if (lobby.staging) {
        match_mods = &lobby.staging->loaded;
    } else {
        snapshot = HttpModsSnapshot();
        if (snapshot->Mods().fatal()) {
            Logger::Warn("[Lobby] Match end: mods root unreadable for '",
                         mods_root_, "'");
        }
        match_mods = &snapshot->Mods();
    }
    const match::modload::DeckDef deck =
        ResolveMatchDeck(match_mods->mods, lobby.settings);
    const bool stats_allowed =
        !lobby.settings.creative &&
        match::server::StatsGateAllows(deck.mods, deck.cards,
                                       match_mods->mods);

    const json state = lobby.session->Engine().ExportState();
    const std::vector<std::string> placements =
        lobby.session->Engine().GetPlacements();

    try {
        auto fut2 = db.RunInTxn([&](Database& db) -> VoidResult {
        if (!lobby.match_id.empty()) {
            (void)db.Exec("DELETE FROM saved_matches WHERE id = ?",
                          {lobby.match_id});
        }

        int match_row_id = 0;
        auto match_status =
            db.Exec("INSERT INTO matches (winner_username) VALUES (?)",
                    {winner});
        if (match_status) {
            auto row = db.QueryOne("SELECT last_insert_rowid() as id", {});
            if (row && row->has_value()) {
                match_row_id = row->value().Get<int>("id");
            }
        } else {
            Logger::Warn("[Lobby DB Error] matches insert failed: ",
                         match_status.error().message);
        }

        for (const auto& player : state.value("players", json::array())) {
            const std::string username =
                player.value("username", std::string());
            if (username.empty()) continue;

            // INFO: pre-swap inserted a participant row for every engine
            //       player, bots included.
            if (match_row_id > 0) {
                (void)db.Exec(
                    "INSERT OR IGNORE INTO match_participants "
                    "(match_id, username) VALUES (?, ?)",
                    {match_row_id, username});
            }

            const bool is_bot = player.value("is_bot", false);
            if (is_bot) continue;

            if (!lobby.match_id.empty()) {
                auto placement_it =
                    std::ranges::find(placements, username);
                std::optional<int> placement;
                if (placement_it != placements.end()) {
                    placement = static_cast<int>(
                                    std::distance(placements.begin(),
                                                  placement_it)) +
                                1;
                }
                const std::string result =
                    (username == winner) ? "win" : "loss";
                (void)db.Exec(
                    "INSERT INTO match_history "
                    "(match_id, username, mode, placement, result, "
                    "ended_reason, ranked) VALUES (?, ?, ?, ?, ?, ?, ?)",
                    {lobby.match_id, username, lobby.settings.mode,
                     placement ? DbValue(*placement) : DbValue(nullptr),
                     result, "completed", stats_allowed ? 1 : 0});
            }

            if (!stats_allowed) continue;

            auto account = db.QueryOne(
                "SELECT 1 FROM users WHERE username = ?", {username});
            if (!account || !account->has_value()) continue;

            (void)db.Exec(
                "INSERT OR IGNORE INTO player_stats (username) VALUES (?)",
                {username});
            const int is_winner = (username == winner) ? 1 : 0;
            (void)db.Exec(R"(
                UPDATE player_stats SET
                    total_wins = total_wins + ?,
                    total_losses = total_losses + ?
                WHERE username = ?
            )", {is_winner, is_winner == 1 ? 0 : 1, username});
        }

        return {};
        });
        try {
            (void)fut2.get();
        } catch (const std::exception& e) {
            Logger::Error("[Lobby DB Error] ", e.what());
        }
        // INFO: the payout normally ran before match_over was sent
        //       (SettleMatchPayout). This call covers the sole-survivor path
        //       and is a no-op for a settled session. It runs after the txn
        //       above, never inside it: the ledger opens its own txn.
        SettleLobbyPayout(lobby, winner);
        // Choice (c): the user-stats cache is process-wide/static on
        // StatsService, so this temporary instance invalidates the same
        // entries read by the long-lived StatsController instance.
        // The leaderboard cache is process-wide too: drop it so the next
        // poll re-queries instead of serving up to 15s of stale ranks.
        {
            StatsService stats_svc;
            for (const auto& player : state.value("players", json::array())) {
                const std::string username = player.value("username", std::string());
                if (username.empty() || player.value("is_bot", false)) continue;
                stats_svc.InvalidateUserStatsCache(username);
            }
            stats_svc.InvalidateLeaderboardCache();
        }
        Logger::Info("[Lobby] Persisted match result for ", lobby.match_id);
    } catch (const std::exception& e) {
        Logger::Error("[Lobby DB Error] ", e.what());
    }
}

/**
 * @brief Persists an aborted match's per-human ledger rows.
 *
 * Mirrors the pre-swap `RecordMatchAborted`: no `matches` row (an abort has
 * no winner), only `match_history` rows marking each human as aborted. The
 * stats gate never applies to an abort.
 *
 * @param lobby Lobby whose live session is being torn down.
 */
void LobbyController::RecordMatchAborted(Lobby& lobby) {
    if (!lobby.session) return;

    auto& db = Database::Get();
    if (!db.IsOpen()) return;

    const json state = lobby.session->Engine().ExportState();

    try {
        auto fut2 = db.RunInTxn([&](Database& db) -> VoidResult {
        if (!lobby.match_id.empty()) {
            (void)db.Exec("DELETE FROM saved_matches WHERE id = ?",
                          {lobby.match_id});
        }

        for (const auto& player : state.value("players", json::array())) {
            const std::string username =
                player.value("username", std::string());
            if (username.empty()) continue;
            if (player.value("is_bot", false)) continue;
            if (lobby.match_id.empty()) continue;

            (void)db.Exec(
                "INSERT INTO match_history "
                "(match_id, username, mode, placement, result, "
                "ended_reason, ranked) VALUES (?, ?, ?, ?, ?, ?, ?)",
                {lobby.match_id, username, lobby.settings.mode,
                 DbValue(nullptr), "aborted", "aborted", 0});
        }

        return {};
        });
        try {
            (void)fut2.get();
        } catch (const std::exception& e) {
            Logger::Error("[Lobby DB Error] ", e.what());
        }
    } catch (const std::exception& e) {
        Logger::Error("[Lobby DB Error] ", e.what());
    }
}

void LobbyController::CancelMatchTimers(uint32_t lobby_id) {
    timer_service_.Cancel("turn_" + std::to_string(lobby_id));
    timer_service_.Cancel("window_" + std::to_string(lobby_id));
    timer_service_.Cancel("ready_" + std::to_string(lobby_id));
}

void LobbyController::SettleMatchPayout(uint32_t lobby_id) {
    Lobby* lobby = GetLobbyById(lobby_id);
    if (lobby == nullptr || !lobby->session) return;
    SettleLobbyPayout(*lobby, lobby->session->Engine().GetWinner());
}

void LobbyController::SettleLobbyPayout(Lobby& lobby,
                                        const std::string& winner) {
    if (!lobby.session || lobby.session->PayoutsSettled()) return;
    // INFO: no economy (tests) or no match id pays nothing; the session still
    //       counts as settled.
    if (economy_ == nullptr || lobby.match_id.empty()) {
        lobby.session->SetPayouts({});
        return;
    }
    uni::economy::PayoutInput payout;
    payout.match_id = lobby.match_id;
    payout.creative = lobby.settings.creative;
    payout.winner = winner;
    payout.now = static_cast<std::int64_t>(std::time(nullptr));
    const json state = lobby.session->Engine().ExportState();
    for (const auto& player : state.value("players", json::array())) {
        const std::string username = player.value("username", std::string());
        if (username.empty()) continue;
        const bool is_bot = player.value("is_bot", false);
        payout.participants.push_back(uni::economy::PayoutParticipant{
            username, is_bot, !is_bot && lobby.QuitBeforeEnd(username)});
    }
    try {
        lobby.session->SetPayouts(uni::economy::PayMatch(*economy_, payout));
    } catch (const std::exception& e) {
        Logger::Error("[Lobby DB Error] payout: ", e.what());
        lobby.session->SetPayouts({});
    }
}

/**
 * @brief Tears down the match for the given lobby after a normal match-over.
 * @param lobby_id ID of the lobby whose match to destroy.
 */
void LobbyController::NotifyMatchOver(uint32_t lobby_id) {
    Lobby* lobby = GetLobbyById(lobby_id);
    if (!lobby) return;
    // INFO: persist before the session is released - winner / placements /
    //       player list all live on the engine.
    if (lobby->session) {
        RecordMatchResult(*lobby, lobby->session->Engine().GetWinner());
    }
    CancelMatchTimers(lobby_id);
    lobby->session.reset();
    lobby->staging.reset();
    lobby->match_id.clear();
    Logger::Info("[MATCH] destroyed after MatchOver in lobby ", lobby_id);
}

/**
 * @brief Validates remaining room configurations and cleans up abandoned empty environments.
 * @param lobby Reference to the checked targeted room instance.
 */
void LobbyController::CheckMatchIntegrity(Lobby& lobby) {
    const bool has_human = std::ranges::any_of(
        lobby.members, [](const LobbyMember& m) { return !m.is_bot; });
    if (lobby.session && (lobby.members.size() < 2 || !has_human)) {
        Logger::Info("[Lobby] Match aborted for lobby ", lobby.id, " due to disconnections.");

        // INFO: The engine never removes a mid-game seat, so an
        //       abort only tears the session down. A sole survivor is
        //       persisted as a completed match (mirroring the pre-swap
        //       `RecordMatchCompleted(winner)`); with no survivors left only
        //       the aborted ledger rows are recorded.
        if (lobby.members.size() == 1 && has_human) {
            const std::string& winner = lobby.members.front().username;
            RecordMatchResult(lobby, winner);
            for (auto& cb : on_match_aborted_) cb(&lobby, winner);
        } else {
            RecordMatchAborted(lobby);
        }

        CancelMatchTimers(lobby.id);
        lobby.session.reset();
        lobby.staging.reset();
        lobby.match_id.clear();
    }
}

/**
 * @brief Triggers immediately on connection open, restoring user binding back into their active room session context.
 * @param ws Incoming pointer to the active raw client socket instance.
 * @param sd Extracted metadata context state owned by the underlying connection.
 */
void LobbyController::OnOpen(AppWebSocket* ws, PerSocketData* sd) {
    // INFO: the saved setting is the truth for an account. A guest has no row,
    //       so it starts with the default (off) and may set it on the socket.
    sd->privacy_mode = AuthService::GetPrivacyMode(sd->username);
    Lobby* lobby = FindLobbyForUser(sd->username);
    if (!lobby) return;

    for (auto& member : lobby->members) {
        if (member.username == sd->username) {
            Logger::Log("[Lobby] Reconnect: ", sd->username, " back in lobby ", lobby->id);

            member.socket          = ws;
            member.privacy_mode    = sd->privacy_mode;
            if (lobby->session && !member.is_spectator) {
                lobby->session->SetSeatPrivacy(sd->username, sd->privacy_mode);
            }
            member.is_connected    = true;
            member.disconnected_at = steady_clock::time_point{};
            sd->lobby_code         = lobby->invite_code;
            sd->lobby_id           = lobby->id;

            // INFO: a reconnect replaces the socket pointer; rebind the live
            //       session so later broadcasts do not target the dead socket.
            //       A spectator is not a session seat, so it rebinds through
            //       the viewer registry.
            if (lobby->session) {
                if (member.is_spectator) {
                    lobby->session->BindViewer(sd->username, ws);
                } else {
                    lobby->session->BindSocket(sd->username, ws);
                }
            }

            broadcaster_.Subscribe(ws, "lobby_" + lobby->invite_code);

            json resp = ws::MakeResponse(ws::ServerAction::kLobbyJoined);
            resp["lobby"] = json({
                {"invite_code", lobby->invite_code},
                {"host",        lobby->host},
                {"members",     MemberListJson(*lobby)},
                {"settings",    lobby->settings},
                {"name",        lobby->name}
            });
            broadcaster_.Send(ws, resp.dump(), uWS::OpCode::TEXT);

            SendMatchStateToSocket(*lobby, ws, sd->username, uWS::OpCode::TEXT);
            BroadcastUpdate(*lobby);
            return;
        }
    }
}

/**
 * @brief Intercepts socket drop frames, setting up transient disconnection grace boundaries.
 * @param ws Connection reference which dropped out of visibility frames.
 * @param sd Socket data structure tracking current connection information.
 */
void LobbyController::OnClose(AppWebSocket* ws, PerSocketData* sd) {
    // INFO: Sweep every lobby for a member bound to this socket instead of
    //       trusting `sd->lobby_code`: the code can name a different lobby
    //       than the one holding the raw pointer, and a member left bound to a
    //       closed socket is sent to through freed memory. Ids are collected
    //       first because the seat-disconnect callbacks may touch `lobbies_`.
    std::vector<uint32_t> bound_lobby_ids;
    for (const auto& [lobby_id, lobby] : lobbies_) {
        for (const auto& member : lobby.members) {
            if (member.username == sd->username && member.socket == ws) {
                bound_lobby_ids.push_back(lobby_id);
                break;
            }
        }
    }

    for (const uint32_t lobby_id : bound_lobby_ids) {
        const auto lobby_it = lobbies_.find(lobby_id);
        if (lobby_it == lobbies_.end()) continue;
        Lobby& lobby = lobby_it->second;

        for (auto& member : lobby.members) {
            if (member.username != sd->username || member.socket != ws) continue;

            Logger::Log("[Lobby] Disconnect: ", sd->username, " in lobby ", lobby.id,
                        ", grace window open");
            member.is_connected    = false;
            member.socket          = nullptr;
            member.disconnected_at = steady_clock::now();
            // INFO: Nulling the member socket is not enough: the
            //       live session still holds the freed `AppWebSocket*` and
            //       would send through it (a disconnected seat is bot-driven
            //       within seconds). Unbind it from the session; a spectator
            //       drops its viewer stream instead.
            if (lobby.session) {
                if (member.is_spectator) {
                    lobby.session->UnbindViewer(sd->username);
                } else {
                    lobby.session->BindSocket(sd->username, nullptr);
                    // INFO: a departed human counts as loaded so the ready
                    //       barrier never waits on a socket that is gone
                    //.
                    if (lobby.session->MarkSeatReady(sd->username, broadcaster_)) {
                        for (auto& cb : on_match_seat_disconnected_) cb(&lobby);
                    }
                }
            }
            BroadcastUpdate(lobby);
            break;
        }
    }
}

/**
 * @brief Allocates structural memory maps for initializing a novel game instance channel.
 * @param ctx Payload context wrapping request sockets and raw buffers.
 * @param message Received raw JSON document mapping initialization preferences.
 */
void LobbyController::HandleCreate(WsContext ctx, const json& message) {
    const std::string& username = ctx.socket_data->username;
    const std::string request_id = ws::GetOr<std::string>(message, "request_id", "");
    auto payload_res = ws::ParsePayload<ws::LobbyCreatePayload>(message);
    if (!payload_res) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                               request_id, payload_res.error().message);
        return;
    }

    if (!ctx.socket_data->lobby_code.empty()) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kAlreadyInLobby,
                               request_id);
        return;
    }

    // INFO: The socket check above is per connection, but an account can hold
    //       several sockets. One lobby per username keeps the member/socket
    //       bindings and the username->lobby mapping consistent, and caps a
    //       single account's share of MAX_LOBBIES.
    if (UserInOtherLobby(username, 0)) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kAlreadyInLobby,
                               request_id);
        return;
    }

    const int max_lobbies = Env::GetInt("MAX_LOBBIES", 200);
    if (static_cast<int>(lobbies_.size()) >= max_lobbies) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInternalError,
                               request_id);
        return;
    }

    uint32_t id = next_id_.fetch_add(1, std::memory_order_relaxed);

    Lobby built = Lobby::Create(id, username, ctx.socket,
        payload_res->is_public.value_or(false), payload_res->name.value_or(username + "'s lobby"),
        Env::GetInt("DEFAULT_TURN_TIME_MS", LobbySettings{}.turn_time_limit_ms),
        [this](const std::string& c) { return code_to_id_.count(c) > 0; },
        absolute_max_lobby_members_);

    // INFO: a default setting must never enter a lobby before its host owns
    //       the rules it names. Today `Lobby::Create` leaves the list empty.
    built.settings.active_mods = uni::lobby::Reconcile(
        built.settings.active_mods, AvailableModsFor(built));

    Lobby& lobby = lobbies_.emplace(id, std::move(built)).first->second;

    if (!match::modload::IsDevContentAllowed()) ApplyFirstDeck(lobby.settings);

    code_to_id_[lobby.invite_code] = id;
    ctx.socket_data->lobby_code = lobby.invite_code;
    ctx.socket_data->lobby_id   = id;
    presence_.SetUserLobby(username, id);

    broadcaster_.Subscribe(ctx.socket, "lobby_" + lobby.invite_code);
    lobby.SyncBots(rng_);

    Logger::Log("[Lobby] Created lobby ", id, " code=", lobby.invite_code, " host=", username);

    auto resp = MakeResponse(ws::ServerAction::kLobbyJoined, request_id);
    resp["lobby"] = json{
        {"invite_code", lobby.invite_code},
        {"host", lobby.host},
        {"members", MemberListJson(lobby)},
        {"settings", lobby.settings},
        {"name", lobby.name}
    };
    broadcaster_.Send(ctx.socket, resp.dump(), ctx.op_code);
}

/**
 * @brief Attaches incoming network contexts to matching pre-configured room environments.
 * @param ctx Payload context wrapping request sockets and raw buffers.
 * @param message Received payload std::string mapping specific target identification tokens.
 */
void LobbyController::HandleJoin(WsContext ctx, const json& message) {
    const std::string request_id = ws::GetOr<std::string>(message, "request_id", "");
    auto payload_res = ws::ParsePayload<ws::LobbyJoinPayload>(message);

    if (!payload_res) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                               request_id, payload_res.error().message);
        return;
    }

    if (!ctx.socket_data->lobby_code.empty()) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kAlreadyInLobby,
                               request_id);
        return;
    }

    std::string code = payload_res->code;
    std::transform(code.begin(), code.end(), code.begin(), ::toupper);

    Lobby* lobby_ptr = GetLobbyByCode(code);
    if (!lobby_ptr) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kLobbyNotFound,
                               request_id);
        return;
    }
    Lobby& lobby = *lobby_ptr;
    const std::string& username = ctx.socket_data->username;

    if (std::ranges::contains(lobby.members, username, &LobbyMember::username)) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kAlreadyMember,
                               request_id);
        return;
    }

    if (UserInOtherLobby(username, lobby.id)) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kAlreadyInLobby,
                               request_id);
        return;
    }

    JoinResult result = lobby.AddOrHijack(username, ctx.socket);

    switch (result.outcome) {
        case JoinOutcome::kHijackedBot:
            Logger::Info("[Game] '", username, "' hijacked ", result.old_bot_name);
            break;
        case JoinOutcome::kJoinedEmptySlot:
            Logger::Info("[Lobby] '", username, "' joined an empty slot.");
            break;
        case JoinOutcome::kJoinedAsSpectator:
            Logger::Info("[Lobby] '", username, "' joined ongoing match as spectator.");
            break;
        case JoinOutcome::kLobbyFull:
            broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kLobbyFull,
                                   request_id);
            return;
    }

    ctx.socket_data->lobby_code = code;
    ctx.socket_data->lobby_id   = lobby.id;
    presence_.SetUserLobby(username, lobby.id);

    std::string topic = "lobby_" + code;
    broadcaster_.Subscribe(ctx.socket, topic);

    auto resp = MakeResponse(ws::ServerAction::kLobbyJoined, request_id);
    resp["lobby"] = json({
        {"invite_code", code},
        {"name",        lobby.name},
        {"host",        lobby.host},
        {"members",     MemberListJson(lobby)},
        {"settings",    lobby.settings}
    });
    broadcaster_.Send(ctx.socket, resp.dump(), ctx.op_code);

    BroadcastUpdate(lobby);

    if (lobby.session) {
        // INFO: A mid-match spectator becomes a session viewer
        //       so it keeps receiving live events after the join snapshot;
        //       seated joiners rebind through the normal socket path.
        if (result.outcome == JoinOutcome::kJoinedAsSpectator) {
            lobby.session->BindViewer(username, ctx.socket);
        }
        SendMatchStateToSocket(lobby, ctx.socket, username, ctx.op_code);
    }
}

/**
 * @brief Joins the caller to the fullest open public lobby with a free slot.
 * @param context Caller's socket/session context.
 * @param message Incoming lobby_quick_join payload.
 */
void LobbyController::HandleQuickJoin(WsContext context, const nlohmann::json& message) {
    const std::string request_id = ws::GetOr<std::string>(message, "request_id", "");

    Lobby* best = nullptr;
    for (auto& [id, lobby] : lobbies_) {
        if (!lobby.settings.is_public) continue;
        if (lobby.session != nullptr) continue;
        if (static_cast<int>(lobby.members.size()) >= lobby.settings.max_players) {
            // A lobby that's full only because bots occupy every seat is
            // still joinable when bot-takeover is enabled, the same
            // hijack condition Lobby::AddOrHijack checks.
            bool hijackable = lobby.settings.allow_bot_takeover &&
                std::ranges::any_of(lobby.members, &LobbyMember::is_bot);
            if (!hijackable) continue;
        }
        if (!best || lobby.members.size() > best->members.size()) best = &lobby;
    }

    if (!best) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kLobbyNotFound, request_id);
        return;
    }

    // Delegates to the same join path HandleJoin uses, rather than
    // duplicating it.
    HandleJoin(context, json({{"action", "lobby_join"}, {"request_id", request_id},
                              {"code", best->invite_code}}));
}

/**
 * @brief Resolves tracking references for re-hooking dropped sessions immediately without data loss.
 * @param ctx Payload context wrapping request sockets and raw buffers.
 * @param message Raw input structure indicating desired identity verification keys.
 */
void LobbyController::HandleRejoin(WsContext ctx, const json& message) {
    const std::string request_id = ws::GetOr<std::string>(message, "request_id", "");
    auto payload_res = ws::ParsePayload<ws::LobbyRejoinPayload>(message);

    if (!payload_res) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                               request_id, payload_res.error().message);
        return;
    }

    std::string code = payload_res->code;
    std::transform(code.begin(), code.end(), code.begin(), ::toupper);

    Lobby* lobby_ptr = GetLobbyByCode(code);
    if (!lobby_ptr) {
        auto resp = MakeResponse(ws::ServerAction::kLobbyEvicted, request_id);
        resp["reason"] = "Lobby expired";
        broadcaster_.Send(ctx.socket, resp.dump(), ctx.op_code);
        return;
    }
    Lobby& lobby = *lobby_ptr;
    const std::string& username = ctx.socket_data->username;

    // INFO: a rejoin only reattaches a seat the user already holds. Letting a
    //       socket that sits in lobby Y rebind lobby X overwrote its
    //       `lobby_code`, so OnClose never cleared Y's member and the session
    //       kept a freed `AppWebSocket*`.
    const bool socket_in_other_lobby = !ctx.socket_data->lobby_code.empty() &&
                                       ctx.socket_data->lobby_code != lobby.invite_code;
    if (socket_in_other_lobby || UserInOtherLobby(username, lobby.id)) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kAlreadyInLobby,
                               request_id);
        return;
    }

    if (std::ranges::contains(lobby.members, username, &LobbyMember::username)) {
        // INFO: a rejoin must rebind the member record and the socket's lobby
        //       metadata exactly like a fresh open
        //       (LobbyController::OnOpen). Rebinding only the live session
        //       leaves `member.socket` and `socket_data->lobby_code` stale, so
        //       OnClose (which keys off `lobby_code`) can never clear the old
        //       socket and the next match broadcast sends through a freed
        //       `AppWebSocket*`.
        for (auto& member : lobby.members) {
            if (member.username != username) continue;
            member.socket          = ctx.socket;
            member.is_connected    = true;
            member.disconnected_at = steady_clock::time_point{};
            break;
        }
        ctx.socket_data->lobby_code = lobby.invite_code;
        ctx.socket_data->lobby_id   = lobby.id;
        presence_.SetUserLobby(username, lobby.id);

        std::string topic = "lobby_" + lobby.invite_code;
        broadcaster_.Subscribe(ctx.socket, topic);

        // INFO: Re-register the reconnecting socket with the
        //       live session (spectator viewer vs seated recipient).
        if (lobby.session) {
            const LobbyMember* member = lobby.FindMember(username);
            if (member != nullptr && member->is_spectator) {
                lobby.session->BindViewer(username, ctx.socket);
            } else {
                lobby.session->BindSocket(username, ctx.socket);
            }
        }

        auto resp = MakeResponse(ws::ServerAction::kLobbyJoined, request_id);
        resp["lobby"] = json({
            {"invite_code", code},
            {"host",        lobby.host},
            {"members",     MemberListJson(lobby)},
            {"settings",    lobby.settings},
            {"name",        lobby.name}
        });

        broadcaster_.Send(ctx.socket, resp.dump(), ctx.op_code);

        SendMatchStateToSocket(lobby, ctx.socket, username, ctx.op_code);

        return;
    }

    broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kNotInLobby, request_id);
}

/**
 * @brief Cleanly unsubscribes channels when an explicit leave event is sent by a player.
 * @param ctx Payload context wrapping request sockets and raw buffers.
 * @param message JSON representation of the leave request payload.
 */
void LobbyController::HandleLeave(WsContext ctx, const json& message) {
    const std::string& username   = ctx.socket_data->username;
    const std::string& code       = ctx.socket_data->lobby_code;
    const std::string  request_id = ws::GetOr<std::string>(message, "request_id", "");

    if (code.empty()) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kNotInLobby,
                               request_id);
        return;
    }

    Lobby* lobby_ptr = GetLobbyByCode(code);
    if (!lobby_ptr) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kLobbyNotFound,
                               request_id);
        return;
    }

    uint32_t id  = lobby_ptr->id;
    bool was_host = (lobby_ptr->host == username);

    bool lobby_still_exists = RemoveMember(id, username, true, request_id, ctx.socket_data);

    if (lobby_still_exists) {
        Lobby* remaining = GetLobbyById(id);
        if (!remaining) return;
        remaining->SyncBots(rng_);
        if (was_host) {
            if (remaining->PromoteNextHost()) {
                Logger::Log("[Lobby] Host auto-passed to ", remaining->host, " in lobby ", id);
                // INFO: the reconcile inside RemoveMember ran while the leaver
                //       was still host. Re-run it against the new host so rules
                //       the old host bought turn off.
                remaining->settings.active_mods = uni::lobby::Reconcile(
                    remaining->settings.active_mods, AvailableModsFor(*remaining));
                SyncDirectorWithHost(*remaining, username);
            }
        }
        BroadcastUpdate(*remaining);
    }
}

/**
 * @brief Returns a public directory of all active joinable lobbies.
 * @param ctx Payload context wrapping request sockets and raw buffers.
 * @param message JSON message block from the client requesting room states.
 */
void LobbyController::HandleList(WsContext ctx, const json& message) {
    std::string request_id = ws::GetOr<std::string>(message, "request_id", "");

    // Fast path: 2s TTL collapses browse bursts (each client polls every 8s;
    // with many browsers the requests spread ~uniformly, so one rebuild
    // serves ~all of them). request_id still echoes per-request.
    const auto now = std::chrono::steady_clock::now();
    if (now < lobby_list_expires_) {
        auto resp = MakeResponse(ws::ServerAction::kLobbyList, request_id);
        resp["lobbies"] = lobby_list_cache_;
        broadcaster_.Send(ctx.socket, resp.dump(), ctx.op_code);
        return;
    }

    json list = json::array();

    for (const auto& [id, lobby] : lobbies_) {
        if (!lobby.settings.is_public) continue;
        // Single pass: count humans + detect any connected seat together
        // (was any_of + count_if: two scans per lobby per poll).
        int humans = 0;
        bool any_connected = false;
        for (const auto& member : lobby.members) {
            if (!member.is_bot) ++humans;
            if (member.is_connected) any_connected = true;
        }

        if (!any_connected) continue;

        std::string status = lobby.session != nullptr ? "in-game"
                       : humans >= lobby.settings.max_players ? "full"
                       : "open";

        list.push_back({
            {"name", lobby.name},
            {"member_count", humans},
            {"bot_count", lobby.members.size() - humans},
            {"max_players", lobby.settings.max_players},
            {"invite_code", lobby.invite_code},
            {"status", status},
            {"active_mods", lobby.settings.active_mods},
            {"allow_bot_takeover", lobby.settings.allow_bot_takeover}
        });
    }

    auto resp = MakeResponse(ws::ServerAction::kLobbyList, request_id);
    resp["lobbies"] = list;
    lobby_list_cache_ = list;
    lobby_list_expires_ = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    broadcaster_.Send(ctx.socket, resp.dump(), ctx.op_code);
}

/**
 * @brief Returns static server metadata (the rule catalog).
 * @param ctx Payload context wrapping request sockets and raw buffers.
 * @param message JSON message block from the client requesting metadata.
 */
void LobbyController::HandleGetMetadata(WsContext ctx, const json& message) {
    std::string request_id = ws::GetOr<std::string>(message, "request_id", "");

    // INFO: the base mod (`uni`) is always on, so it is never offered as a
    //       toggleable rule. The rule rows come from the picker catalogue,
    //       which never stages; only the texts listing below needs a loaded
    //       official mod.
    json available_rules = json::array();
    json mod_texts = json::array();
    const std::string username =
        ctx.socket_data != nullptr ? ctx.socket_data->username : std::string {};

    const uni::avatar::RuleCatalogue& rules =
        uni::avatar::RuleCatalogue::Instance();
    const std::vector<std::string>& official_mods = rules.OfficialMods();

    // INFO: one official lease per process backs the texts listing; Workshop
    //       texts stay out of it, because retaining their plaintext for a list
    //       is exactly what the picker must not do.
    const std::shared_ptr<const ModsSnapshot> snapshot = HttpModsSnapshot();
    const match::modload::LoadResult& loaded = snapshot->Mods();
    if (loaded.fatal()) {
        Logger::Warn("[Lobby] Metadata: mods root unreadable for '", mods_root_,
                     "'");
    } else {
        mod_texts = match::view::DefsBuilder::BuildTextListing(loaded.mods);
    }

    workshop::WorkshopViewer viewer;
    std::string key = "anon";
    if (mod_cache_ != nullptr) {
        if (const auto resolved = mod_cache_->ViewerFor(username)) {
            viewer = *resolved;
            key = std::to_string(viewer.user_id) + ':' + viewer.username;
        } else if (!username.empty()) {
            key = "unknown:" + username;
        }
    }
    const auto catalog = CatalogFor({viewer}, key);
    for (const auto& entry : *catalog) {
        const std::string& mod_id = entry.local_id;
        if (match::modload::IsBaseModId(mod_id)) continue;

        // INFO: an official mod free to every requester names no item; a sold
        //       official mod names the cheapest item that grants it. A Workshop
        //       row is present only because this viewer may use it, so it is
        //       owned as-is. An unknown official-tree mod is neither.
        const bool free_official = entry.origin == "official"
            && std::ranges::find(official_mods, mod_id) != official_mods.end();
        bool owned = free_official || entry.origin == "workshop";
        json item = nullptr;
        if (entry.origin == "official" && !free_official) {
            int cheapest_price = 0;
            for (const uni::avatar::RuleSet& rule : rules.All()) {
                if (std::ranges::find(rule.mods, mod_id) == rule.mods.end()) {
                    continue;
                }
                if (item.is_null() || rule.price < cheapest_price) {
                    cheapest_price = rule.price;
                    item = rule.id;
                }
                if (!owned && economy_ != nullptr && !username.empty()
                    && economy_->OwnsItem(username, rule.id)) {
                    owned = true;
                }
            }
        }

        available_rules.push_back({
            {"id",          mod_id},
            {"label",       entry.name},
            {"description", entry.description},
            {"origin",      entry.origin},
            {"owned",       owned},
            {"item",        std::move(item)}
        });
    }

    auto resp = MakeResponse(ws::ServerAction::kMetadata, request_id);
    resp["available_rules"] = std::move(available_rules);
    resp["mods"] = std::move(mod_texts);
    broadcaster_.Send(ctx.socket, resp.dump(), ctx.op_code);
}

json LobbyController::DeckCatalogJson(
    const std::vector<match::modload::LoadedMod>& mods) {
    json decks = json::array();
    for (const auto& mod : mods) {
        for (const auto& deck : mod.decks) {
            // INFO: a deck is invalid when it requires a mod that is missing or
            //       failed validation; the client marks it and match
            //       start refuses it (fail closed at the match boundary).
            bool valid = true;
            for (const auto& required : deck.mods) {
                if (!HasLoadedMod(mods, required)) {
                    valid = false;
                    break;
                }
            }
            // INFO: the lobby form is built from the declarations of the deck's
            //       mods: only `visibility: lobby` integer settings appear.
            json setting_decls = json::array();
            for (const auto& declaring : mods) {
                if (std::ranges::find(deck.mods, declaring.manifest.id) == deck.mods.end()) {
                    continue;
                }
                for (const auto& decl : declaring.manifest.settings) {
                    if (!decl.lobby_visible || decl.type != "int") continue;
                    const auto bounds = match::modload::BoundsOf(decl);
                    json entry = {{"key", declaring.manifest.id + ":" + decl.id},
                                  {"mod", declaring.manifest.id},
                                  {"label", decl.label},
                                  {"unit", decl.unit},
                                  {"step", decl.step},
                                  {"default", decl.default_value}};
                    if (bounds.low.has_value()) entry["min"] = *bounds.low;
                    if (bounds.high.has_value()) entry["max"] = *bounds.high;
                    setting_decls.push_back(std::move(entry));
                }
            }
            // INFO: the editor seeds its card steppers and settings from the
            //       loaded deck, so it never re-parses mod JSON. Counts come
            //       from the compiled multiset; an absent bag is `{}`.
            json cards = json::object();
            for (const auto& [kind, count] : deck.cards) cards[kind] = count;
            json deck_settings =
                deck.settings.is_object() ? deck.settings : json::object();
            decks.push_back({
                {"id",            deck.id},
                {"name",          deck.name},
                {"namespace",     deck.namespace_id},
                {"mods",          deck.mods},
                {"cards",         std::move(cards)},
                {"settings",      std::move(deck_settings)},
                {"valid",         valid},
                {"setting_decls", std::move(setting_decls)}
            });
        }
    }
    return json{{"decks", decks}};
}

json LobbyController::ModsReportJson(
    const match::modload::LoadResult& loaded,
    std::string_view root_prefix) {
    // INFO: a reported path is server layout. Only a path that stays inside
    //       the scanned root is sent, and always relative to it.
    auto relative = [root_prefix](const std::string& raw) {
        std::string path = raw;
        if (path.starts_with("./")) path.erase(0, 2);
        std::string root(root_prefix);
        while (!root.empty() && root.back() == '/') root.pop_back();
        if (root.empty() || path.size() <= root.size()) return std::string {};
        if (path.compare(0, root.size(), root) != 0) return std::string {};
        // INFO: the root must end at a separator, or `mods-old/x` would look
        //       like a child of `mods`.
        if (path[root.size()] != '/') return std::string {};
        return path.substr(root.size() + 1);
    };
    auto path_entry = [&relative](const auto& issue) {
        json entry = {{"check", issue.check},
                      {"artifact", issue.artifact},
                      {"message", issue.message}};
        const std::string path = relative(issue.path);
        if (!path.empty()) entry["path"] = path;
        return entry;
    };

    json mods = json::array();
    for (const auto& report : loaded.reports) {
        json errors = json::array();
        for (const auto& error : report.errors) errors.push_back(path_entry(error));
        json warnings = json::array();
        for (const auto& warning : report.warnings) {
            warnings.push_back(path_entry(warning));
        }
        mods.push_back({
            {"id",          report.mod_id},
            {"ok",          report.ok},
            {"errors",      std::move(errors)},
            {"warnings",    std::move(warnings)},
            {"asset_count", report.asset_count},
            {"asset_bytes", report.asset_bytes}
        });
    }
    return json{{"mods", mods}};
}

bool LobbyController::ApplyDeckSnapshot(
    LobbySettings& settings,
    const std::vector<match::modload::LoadedMod>& mods,
    const std::string& deck_id) {
    const match::modload::DeckDef* found = nullptr;
    for (const auto& mod : mods) {
        for (const auto& deck : mod.decks) {
            // INFO: accept both the full `namespace:id` form and the bare
            //       local id that GET /api/decks returns.
            if (deck.deck_id == deck_id || deck.id == deck_id) {
                found = &deck;
                break;
            }
        }
        if (found != nullptr) break;
    }
    if (found == nullptr) return false;

    json snapshot = json::object();
    snapshot["id"]        = found->id;
    snapshot["name"]      = found->name;
    snapshot["namespace"] = found->namespace_id;
    snapshot["mods"]      = found->mods;
    snapshot["cards"]     = json::object();
    for (const auto& [kind, count] : found->cards) {
        snapshot["cards"][kind] = count;
    }
    snapshot["settings"] = found->settings;
    if (!found->deal.is_null()) snapshot["deal"] = found->deal;
    settings.deck = std::move(snapshot);
    return true;
}

std::shared_ptr<const std::vector<match::modload::LoadedMod>>
LobbyController::ActiveModSet(
    const std::vector<match::modload::LoadedMod>& loaded,
    const std::vector<std::string>& required) {
    std::vector<const match::modload::LoadedMod*> selected;
    std::string key;
    for (const auto& mod : loaded) {
        const bool required_by_deck = std::ranges::any_of(
            required, [&mod](const std::string& id) {
                return mod.manifest.id == id;
            });
        if (!required_by_deck) continue;
        selected.push_back(&mod);
        key += mod.manifest.id + ':' + mod.content_hash + ';';
    }
    std::erase_if(shared_mod_sets_,
                  [](const auto& entry) { return entry.second.expired(); });
    if (auto alive = shared_mod_sets_[key].lock()) return alive;

    auto fresh =
        std::make_shared<std::vector<match::modload::LoadedMod>>();
    for (const auto* mod : selected) fresh->push_back(*mod);
    shared_mod_sets_[key] = fresh;
    return fresh;
}

std::shared_ptr<const match::engine::AssemblyContent>
LobbyController::ActiveAssemblyContent(
    const std::vector<match::modload::LoadedMod>& active,
    const match::modload::DeckDef& deck, std::string& error) {
    // INFO: order matters: the frozen kind index and system dispatch follow
    //       `deck.mods`, so the key includes the ordered id list, not just the
    //       set of hashes.
    std::string key;
    for (const std::string& id : deck.mods) {
        key += id;
        key += ':';
        for (const auto& mod : active) {
            if (mod.manifest.id != id) continue;
            key += mod.content_hash;
            break;
        }
        key += ';';
    }
    std::erase_if(shared_content_sets_,
                  [](const auto& entry) { return entry.second.expired(); });
    if (auto alive = shared_content_sets_[key].lock()) return alive;

    match::engine::AssemblyContentResult prepared =
        match::engine::MatchAssembler::PrepareContent(active, deck);
    if (!prepared.ok()) {
        error = prepared.error->check + ": " + prepared.error->message;
        return nullptr;
    }
    // INFO: `defs` depends only on the content, so build it once here and let
    //       every match with this mod set serve the same DOM. Read-only after
    //       this point; sessions fall back to their own build when it is null.
    prepared.content->defs = std::make_shared<const nlohmann::json>(
        match::view::DefsBuilder::Build(*prepared.content, active));
    shared_content_sets_[key] = prepared.content;
    return prepared.content;
}

match::modload::LoadResult LobbyController::ScanAndValidateMods() const {
    match::modload::LoadResult loaded =
        match::modload::ScanModsDirectory(mods_root_);
    if (loaded.fatal()) return loaded;
    // INFO: the ordered validation stages (uni, events, streaks,
    //       presentations, texts) run at load; a failing mod is left out.
    const match::modload::SemanticValidator validator(
        Env::Get("UNI_SCHEMA_DIR", "contract/schemas"));
    match::modload::ValidateLoadedMods(loaded, validator);
    return loaded;
}

std::shared_ptr<const LobbyController::ModsSnapshot>
LobbyController::HttpModsSnapshot() const {
    if (mod_cache_ != nullptr) {
        // INFO: the staged cache replaces the TTL rescan. The default lease is
        //       the official set, built once per process; a registry write
        //       never changes official content.
        const match::modload::StagingLease lease = DefaultLease();
        if (lease) {
            std::lock_guard<std::mutex> guard(mods_snapshot_mutex_);
            if (!mods_snapshot_ || mods_snapshot_->lease != lease) {
                ModsSnapshot built;
                built.lease = lease;
                built.built_at = std::chrono::steady_clock::now();
                mods_snapshot_ =
                    std::make_shared<const ModsSnapshot>(std::move(built));
            }
            return mods_snapshot_;
        }
    }
    constexpr auto kTtl = std::chrono::seconds(5);
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> guard(mods_snapshot_mutex_);
    if (mods_snapshot_ && now - mods_snapshot_->built_at < kTtl) {
        return mods_snapshot_;
    }
    // INFO: unauthenticated routes share one short-lived scan so request rate
    //       cannot drive filesystem parsing and validation.
    match::modload::LoadResult loaded = ScanAndValidateMods();
    auto index = match::modload::AssetIndex::Build(loaded);
    mods_snapshot_ = std::make_shared<const ModsSnapshot>(
        ModsSnapshot{{}, std::move(loaded), std::move(index), now, mods_root_});
    return mods_snapshot_;
}

std::shared_ptr<const std::vector<match::modload::ModCatalogEntry>>
LobbyController::CatalogFor(
    const std::vector<workshop::WorkshopViewer>& viewers,
    const std::string& key) const {
    if (mod_cache_ == nullptr) {
        // INFO: with the Workshop off the picker is the official scan, which
        //       is already cached behind the snapshot.
        const std::shared_ptr<const ModsSnapshot> snapshot = HttpModsSnapshot();
        auto entries =
            std::make_shared<std::vector<match::modload::ModCatalogEntry>>();
        entries->reserve(snapshot->Mods().mods.size());
        for (const auto& mod : snapshot->Mods().mods) {
            match::modload::ModCatalogEntry entry;
            entry.id = mod.manifest.id;
            entry.local_id = mod.manifest.id;
            entry.version = mod.manifest.version;
            entry.origin = "official";
            entry.dev_only = mod.manifest.dev_only;
            entry.name = mod.manifest.name;
            entry.description = mod.manifest.description;
            entries->push_back(std::move(entry));
        }
        return entries;
    }
    constexpr auto kTtl = std::chrono::seconds(60);
    const std::uint64_t generation = mod_cache_->Generation();
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> guard(catalog_mutex_);
        const auto found = catalog_cache_.find(key);
        if (found != catalog_cache_.end()
            && found->second.generation == generation
            && now - found->second.built_at < kTtl) {
            return found->second.entries;
        }
    }
    // INFO: candidates only. Listing must never decrypt, extract, scan or hash
    //       an asset, and must never hold a private lease.
    auto entries = std::make_shared<const std::vector<match::modload::ModCatalogEntry>>(
        mod_cache_->Catalog(viewers));
    {
        std::lock_guard<std::mutex> guard(catalog_mutex_);
        if (catalog_cache_.size() > 128) {
            std::erase_if(catalog_cache_, [&now, kTtl](const auto& entry) {
                return now - entry.second.built_at >= kTtl;
            });
            if (catalog_cache_.size() > 128) catalog_cache_.clear();
        }
        catalog_cache_[key] = CatalogCacheEntry{generation, now, entries};
    }
    return entries;
}

void LobbyController::SetModCache(
    std::shared_ptr<match::modload::ModCache> cache) {
    std::lock_guard<std::mutex> guard(mods_snapshot_mutex_);
    mod_cache_ = std::move(cache);
    mods_snapshot_.reset();
    default_lease_.reset();
    std::lock_guard<std::mutex> catalog_guard(catalog_mutex_);
    catalog_cache_.clear();
}

match::modload::StagingLease LobbyController::DefaultLease() const {
    std::lock_guard<std::mutex> guard(mods_snapshot_mutex_);
    if (default_lease_) return default_lease_;
    if (mod_cache_ == nullptr) return {};
    // INFO: the default lease is the shipped content. Workshop candidates are
    //       excluded even if one reuses an official local id.
    auto acquired = mod_cache_->AcquireUnion({}, "", mod_cache_->Source().OfficialIds(),
                                             /*official_only=*/true);
    if (!acquired) {
        Logger::Error("[Lobby] cannot stage the official mod set: ",
                      acquired.error().message);
        return {};
    }
    default_lease_ = std::move(*acquired);
    return default_lease_;
}

const match::modload::LoadResult& LobbyController::ModsSnapshot::Mods() const {
    return lease ? lease->loaded : loaded;
}

const match::modload::AssetIndex& LobbyController::ModsSnapshot::Assets()
    const {
    return lease ? lease->index : index;
}

std::string LobbyController::ModsSnapshot::Root() const {
    return lease ? lease->root.string() : root;
}

std::vector<workshop::WorkshopViewer> LobbyController::LobbyViewers(
    const Lobby& lobby) const {
    std::vector<workshop::WorkshopViewer> viewers;
    if (mod_cache_ == nullptr) return viewers;
    // INFO: a seated member's own private or draft mod joins the union; a
    //       spectator's does not.
    for (const LobbyMember& member : lobby.members) {
        if (member.is_bot || member.seat_index < 0) continue;
        if (const auto viewer = mod_cache_->ViewerFor(member.username)) {
            viewers.push_back(*viewer);
        }
    }
    if (viewers.empty()) {
        if (const auto host = mod_cache_->ViewerFor(lobby.host)) {
            viewers.push_back(*host);
        }
    }
    return viewers;
}

std::vector<std::string> LobbyController::OwnAvailableMods(
    const std::string& username) const {
    // INFO: one user's own union: official from the picker catalogue, their
    //       owned rule sets, and the Workshop local ids that user may see.
    //       Official wins a local-id collision, so a Workshop mod can never
    //       shadow a shipped one here.
    std::vector<workshop::WorkshopViewer> viewers;
    std::string key = "user:" + username;
    if (mod_cache_ != nullptr) {
        if (const auto viewer = mod_cache_->ViewerFor(username)) {
            viewers.push_back(*viewer);
            key = "user:" + std::to_string(viewer->user_id) + ':'
                + viewer->username;
        }
    }
    const auto catalog = CatalogFor(viewers, key);

    std::vector<std::string> official_ids;
    std::vector<std::string> workshop_ids;
    std::vector<std::string> dev_official_ids;
    official_ids.reserve(catalog->size());
    for (const auto& entry : *catalog) {
        if (entry.origin == "official") {
            official_ids.push_back(entry.local_id);
            if (entry.dev_only) dev_official_ids.push_back(entry.local_id);
        } else {
            workshop_ids.push_back(entry.local_id);
        }
    }

    std::vector<uni::lobby::ModProvider> providers;
    if (economy_ != nullptr) {
        uni::lobby::ModProvider provider;
        for (const uni::avatar::RuleSet& rule :
             uni::avatar::RuleCatalogue::Instance().All()) {
            if (economy_->OwnsItem(username, rule.id)) {
                provider.mods.push_back(rule.id);
            }
        }
        providers.push_back(std::move(provider));
    }

    std::vector<std::string> available =
        uni::lobby::AvailableMods(official_ids, providers);
    available.insert(available.end(), workshop_ids.begin(), workshop_ids.end());
    // INFO: a development-only mod has no shop rule set, so the ownership gate
    //       above can never name it. On a development server every dev mod is
    //       available; a production scan does not load them at all.
    if (match::modload::IsDevContentAllowed()) {
        available.insert(available.end(), dev_official_ids.begin(),
                         dev_official_ids.end());
    }

    // INFO: the base mod is always on and is never sold, so it is never in
    //       `official.json`. The gate below must still accept it.
    const std::string base(match::modload::kBaseModId);
    if (std::ranges::find(official_ids, base) != official_ids.end()) {
        available.push_back(base);
    }
    std::ranges::sort(available);
    available.erase(std::unique(available.begin(), available.end()),
                    available.end());
    return available;
}

std::vector<std::string> LobbyController::AvailableModsFor(
    const Lobby& lobby) const {
    // INFO: availability is the union over the seated members (design D6):
    //       official mods, each member's owned rule sets, and the Workshop
    //       local ids a member may use. A spectator contributes nothing.
    std::vector<std::string> available;
    for (const std::vector<std::string>& member : MemberAvailableMods(lobby)) {
        available.insert(available.end(), member.begin(), member.end());
    }
    std::ranges::sort(available);
    available.erase(std::unique(available.begin(), available.end()),
                    available.end());
    return available;
}

std::vector<std::vector<std::string>> LobbyController::MemberAvailableMods(
    const Lobby& lobby) const {
    std::vector<std::vector<std::string>> members;
    for (const LobbyMember& member : lobby.members) {
        if (member.is_bot || member.seat_index < 0) continue;
        members.push_back(OwnAvailableMods(member.username));
    }
    if (members.empty()) {
        members.push_back(OwnAvailableMods(lobby.host));
    }
    return members;
}

std::shared_ptr<const std::vector<match::modload::LoadedMod>>
LobbyController::StagedModsFor(
    const std::string& username,
    const std::vector<std::string>& required) const {
    const std::shared_ptr<const ModsSnapshot> snapshot = HttpModsSnapshot();
    if (snapshot->Mods().fatal()) return nullptr;
    auto official = std::make_shared<const std::vector<match::modload::LoadedMod>>(
        snapshot->Mods().mods);
    if (mod_cache_ == nullptr) return official;

    // INFO: an official id never stages; the default lease already holds the
    //       shipped content. A Workshop id stages through this caller's own
    //       view, so a private mod another user owns is never used here.
    bool official_only = true;
    const std::vector<std::string>& official_ids =
        mod_cache_->Source().OfficialIds();
    for (const std::string& id : required) {
        if (!std::ranges::contains(official_ids, id)) {
            official_only = false;
            break;
        }
    }
    if (official_only) return official;

    auto acquired = mod_cache_->AcquireForUsername(username, required);
    if (!acquired) {
        Logger::Error("[Deck] cannot stage the deck's mods for '", username,
                      "': ", acquired.error().message);
        return nullptr;
    }
    // INFO: the lease is local. The returned copy is metadata only; a staged
    //       private folder is reclaimed when the lease dies.
    return std::make_shared<const std::vector<match::modload::LoadedMod>>(
        (*acquired)->loaded.mods);
}

Result<int> LobbyController::UserIdFor(const std::string& username) const {
    auto row = Database::Get().QueryOne(
        "SELECT id FROM users WHERE username = ?;", {username});
    if (!row) return std::unexpected(row.error());
    if (!row->has_value()) return std::unexpected(Error::NotFound("no such user"));
    return row.value()->Get<int>("id");
}

Result<uni::decks::ResolvedDeck> LobbyController::ResolveSavedDeck(
    const Lobby& lobby, const uni::decks::DeckRow& deck) const {
    const std::shared_ptr<const ModsSnapshot> snapshot = HttpModsSnapshot();
    if (snapshot->Mods().fatal()) {
        return std::unexpected(Error::Internal("the mods folder cannot be scanned"));
    }
    bool official_only = mod_cache_ == nullptr;
    if (mod_cache_ != nullptr) {
        const std::vector<std::string> official_ids =
            mod_cache_->Source().OfficialIds();
        official_only = true;
        for (const std::string& id : deck.mods) {
            if (!std::ranges::contains(official_ids, id)) {
                official_only = false;
                break;
            }
        }
    }

    const std::vector<match::modload::LoadedMod>* staged =
        &snapshot->Mods().mods;
    match::modload::StagingLease lease;
    if (!official_only) {
        auto acquired = mod_cache_->AcquireUnion(
            LobbyViewers(lobby), lobby.host, deck.mods);
        if (!acquired) {
            return std::unexpected(Error::InvalidInput(acquired.error().message));
        }
        lease = std::move(*acquired);
        staged = &lease->loaded.mods;
    }
    return uni::decks::Resolve(deck, *staged);
}

Result<uni::decks::DeckRow> LobbyController::LobbyDeckRow(
    const Lobby& lobby) const {
    if (!DeckSnapshotHasCards(lobby.settings.deck)) {
        return std::unexpected(
            Error::InvalidInput("the lobby has no deck to save"));
    }
    std::vector<std::string> required = lobby.settings.active_mods;
    const auto mods = lobby.settings.deck.find("mods");
    if (mods != lobby.settings.deck.end() && mods->is_array()) {
        for (const auto& value : *mods) {
            if (value.is_string()) required.push_back(value.get<std::string>());
        }
    }
    std::ranges::sort(required);
    required.erase(std::unique(required.begin(), required.end()),
                   required.end());

    const std::shared_ptr<const ModsSnapshot> snapshot = HttpModsSnapshot();
    if (snapshot->Mods().fatal()) {
        return std::unexpected(Error::Internal("the mods folder cannot be scanned"));
    }
    bool official_only = mod_cache_ == nullptr;
    if (mod_cache_ != nullptr) {
        const std::vector<std::string> official_ids =
            mod_cache_->Source().OfficialIds();
        official_only = true;
        for (const std::string& id : required) {
            if (!std::ranges::contains(official_ids, id)) {
                official_only = false;
                break;
            }
        }
    }

    const std::vector<match::modload::LoadedMod>* staged =
        &snapshot->Mods().mods;
    match::modload::StagingLease lease;
    if (!official_only) {
        auto acquired = mod_cache_->AcquireUnion(
            LobbyViewers(lobby), lobby.host, required);
        if (!acquired) {
            return std::unexpected(Error::InvalidInput(acquired.error().message));
        }
        lease = std::move(*acquired);
        staged = &lease->loaded.mods;
    }

    // INFO: rebuild against the same staged set the lobby would play. A
    //       missing base deck is content trouble in an existing lobby, not a
    //       missing lobby, so it stays an invalid-input answer.
    auto row = uni::decks::FromSnapshot(lobby.settings.deck,
                                        lobby.settings.active_mods, *staged);
    if (!row) return std::unexpected(Error::InvalidInput(row.error().message));
    row->name        = lobby.settings.deck.value("name", "");
    row->description = "";
    row->visibility  = "private";
    row->copy_of     = lobby.settings.saved_deck_uid;
    return *row;
}

Result<uni::decks::DeckRow> LobbyController::LobbyDeckFor(
    int lobby_id, const std::string& username) {
    Lobby* lobby = GetLobbyById(static_cast<uint32_t>(lobby_id));
    if (lobby == nullptr || lobby->FindMember(username) == nullptr) {
        return std::unexpected(Error::NotFound("lobby not found"));
    }
    return LobbyDeckRow(*lobby);
}

bool LobbyController::UserInOtherLobby(const std::string& username, uint32_t except_lobby_id) {
    const uint32_t lobby_id = presence_.GetUserLobbyId(username);
    if (lobby_id == 0) return false;

    const auto it = lobbies_.find(lobby_id);
    if (it == lobbies_.end() || it->second.FindMember(username) == nullptr) {
        // INFO: stale mapping (lobby gone or seat removed): drop it so the
        //       user is not locked out of creating or joining.
        presence_.ClearUserLobby(username);
        return false;
    }
    return lobby_id != except_lobby_id;
}

void LobbyController::ApplyFirstDeck(LobbySettings& settings) {
    const std::shared_ptr<const ModsSnapshot> snapshot = HttpModsSnapshot();
    if (snapshot->Mods().fatal()) return;
    for (const auto& mod : snapshot->Mods().mods) {
        if (mod.decks.empty()) continue;
        ApplyDeckSnapshot(settings, snapshot->Mods().mods, mod.decks.front().deck_id);
        return;
    }
}

void LobbyController::HandleListDecks(AppResponse* res) {
    const std::shared_ptr<const ModsSnapshot> snapshot = HttpModsSnapshot();
    const match::modload::LoadResult& loaded = snapshot->Mods();
    if (loaded.fatal()) {
        Logger::Error("[Deck] Mods root unreadable for '", mods_root_, "'");
        res->writeStatus("500 Internal Server Error")
           ->writeHeader("Content-Type", "application/json")
           ->end(json{{"error", "mods scan failed"}}.dump());
        return;
    }

    res->writeHeader("Content-Type", "application/json")
       ->end(DeckCatalogJson(loaded.mods).dump());
}

void LobbyController::HandleListMods(AppResponse* res) {
    // INFO: official diagnostics come from the cached default lease (one scan
    //       per process). Workshop rows come from the picker catalogue, so a
    //       visitor listing mods never stages or hashes a Workshop asset.
    const std::shared_ptr<const ModsSnapshot> snapshot = HttpModsSnapshot();
    const match::modload::LoadResult& loaded = snapshot->Mods();
    if (loaded.fatal()) {
        Logger::Error("[Mods] Mods root unreadable for '", mods_root_, "'");
        res->writeStatus("500 Internal Server Error")
           ->writeHeader("Content-Type", "application/json")
           ->end(json{{"error", "mods scan failed"}}.dump());
        return;
    }

    json body = ModsReportJson(loaded, snapshot->Root());
    if (mod_cache_ != nullptr) {
        std::set<std::string> reported;
        for (const auto& report : loaded.reports) {
            reported.insert(report.mod_id);
        }
        const auto catalog = CatalogFor({}, "anon");
        for (const auto& entry : *catalog) {
            if (entry.origin != "workshop") continue;
            // INFO: an official report already owns this id; never list the
            //       colliding Workshop row twice.
            if (reported.contains(entry.local_id)) continue;
            body["mods"].push_back({
                {"id",          entry.local_id},
                {"origin",      entry.origin},
                {"version",     entry.version},
                {"ok",          true},
                {"errors",      json::array()},
                {"warnings",    json::array()},
                {"asset_count", 0},
                {"asset_bytes", 0}
            });
        }
    }

    res->writeHeader("Content-Type", "application/json")
       ->end(body.dump());
}

void LobbyController::HandleAsset(AppResponse* res, AppRequest* req) {
    const std::string mod_id(req->getParameter(0));
    const std::string bundle_id(req->getParameter(1));
    const std::string slot(req->getParameter(2));
    const std::string tier(req->getParameter(3));
    const std::string hash(req->getParameter(4));

    // INFO: only indexed id+hash tuples can ever resolve, so no path is
    //       reachable from the URL. With the staged cache on, the route goes
    //       through the process-wide registry: an entry answers only while its
    //       staged set is alive, and a dead entry is a 404. A miss first
    //       stages the official set once, so an asset is servable before any
    //       lobby exists.
    std::string path;
    std::string content_type;
    if (mod_cache_ != nullptr) {
        auto asset = match::modload::AssetRegistry::Instance().Resolve(
            mod_id, bundle_id, slot, tier, hash);
        if (!asset) {
            const match::modload::StagingLease lease = DefaultLease();
            if (lease) {
                asset = match::modload::AssetRegistry::Instance().Resolve(
                    mod_id, bundle_id, slot, tier, hash);
            }
        }
        if (!asset) {
            res->writeStatus("404 Not Found")->end();
            return;
        }
        path = asset->path;
        content_type = asset->content_type;
    } else {
        const std::shared_ptr<const ModsSnapshot> snapshot = HttpModsSnapshot();
        const match::modload::LoadResult& loaded = snapshot->Mods();
        if (loaded.fatal()) {
            res->writeStatus("500 Internal Server Error")
               ->writeHeader("Content-Type", "application/json")
               ->end(json{{"error", "mods scan failed"}}.dump());
            return;
        }
        const match::modload::AssetIndex& index = snapshot->Assets();
        const match::modload::AssetEntry* entry =
            index.Resolve(mod_id, bundle_id, slot, tier, hash);
        if (entry == nullptr) {
            res->writeStatus("404 Not Found")->end();
            return;
        }
        path = entry->path;
        content_type = entry->content_type;
    }
    if (content_type.empty()) {
        res->writeStatus("404 Not Found")->end();
        return;
    }

    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        res->writeStatus("404 Not Found")->end();
        return;
    }
    const std::string bytes((std::istreambuf_iterator<char>(in)),
                            std::istreambuf_iterator<char>());
    // INFO: recompute and verify; a changed asset is a new URL, so a mismatch
    //       means the id/hash pair is stale or forged.
    if (match::modload::ShortContentHash(bytes) != hash) {
        res->writeStatus("404 Not Found")->end();
        return;
    }

    res->writeStatus("200 OK")
       ->writeHeader("Content-Type", content_type)
       ->writeHeader("X-Content-Type-Options", "nosniff")
       ->writeHeader("Cache-Control", "public, max-age=31536000, immutable")
       ->writeHeader("ETag", "\"" + hash + "\"")
       ->end(bytes);
}

void LobbyController::SyncDirectorWithHost(Lobby& lobby, const std::string& previous_host) {
    if (!lobby.session || lobby.session->Engine().IsMatchOver()
        || !lobby.settings.creative) {
        return;
    }
    if (previous_host == lobby.host) return;
    lobby.session->SetDirector(previous_host, false);
    // INFO: a departed host's seat is renamed to a bot, and the rename carries
    //       the director flag with it. Bots never hold the projection, so drop
    //       it from every bot seat as well.
    for (const LobbyMember& member : lobby.members) {
        if (member.is_bot) lobby.session->SetDirector(member.username, false);
    }
    lobby.session->SetDirector(lobby.host, true);
}

/**
 * @brief Transfers room ownership permissions to another human user in the lobby.
 * @param ctx Payload context wrapping request sockets and raw buffers.
 * @param message Payload specifying targeted user label parameters.
 */
void LobbyController::HandlePromote(WsContext ctx, const json& message) {
    const std::string& code       = ctx.socket_data->lobby_code;
    const std::string& request_id = ws::GetOr<std::string>(message, "request_id", "");
    auto payload_res = ws::ParsePayload<ws::LobbyPromotePayload>(message);

    if (!payload_res) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                               request_id);
        return;
    }

    const std::string& username = payload_res->username;

    Lobby* lobby_ptr = GetLobbyByCode(code);
    if (!lobby_ptr) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kLobbyNotFound,
                               request_id);
        return;
    }
    Lobby& lobby = *lobby_ptr;

    if (ctx.socket_data->username != lobby.host) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kNotHost, request_id);
        return;
    }

    auto target_it = std::ranges::find(lobby.members, username, &LobbyMember::username);

    if (target_it == lobby.members.end()) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kUserNotInLobby,
                               request_id);
        return;
    }

    if (target_it->is_bot) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kCannotPromoteBot,
                               request_id);
        return;
    }

    const std::string previous_host = lobby.host;
    lobby.host = username;
    // INFO: the host is the only Phase 1 mod provider, so rules the previous
    //       host bought turn off when the new host does not own them.
    lobby.settings.active_mods = uni::lobby::Reconcile(
        lobby.settings.active_mods, AvailableModsFor(lobby));
    SyncDirectorWithHost(lobby, previous_host);
    BroadcastUpdate(lobby);
}

/**
 * @brief Evicts a target entity out of the active channel scope maps.
 * @param ctx Payload context wrapping request sockets and raw buffers.
 * @param message Input mapping parameters declaring execution constraints.
 */
void LobbyController::HandleKick(WsContext ctx, const json& message) {
    const std::string& code       = ctx.socket_data->lobby_code;
    const std::string& request_id = ws::GetOr<std::string>(message, "request_id", "");
    auto payload_res = ws::ParsePayload<ws::LobbyKickPayload>(message);

    if (!payload_res) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                               request_id);
        return;
    }

    const std::string& username = payload_res->username;

    Lobby* lobby_ptr = GetLobbyByCode(code);
    if (!lobby_ptr) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kLobbyNotFound,
                               request_id);
        return;
    }
    Lobby& lobby = *lobby_ptr;

    if (ctx.socket_data->username != lobby.host) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kNotHost, request_id);
        return;
    }

    if (username == lobby.host) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kCannotKickSelf,
                               request_id);
        return;
    }

    auto target_it = std::ranges::find(lobby.members, username, &LobbyMember::username);

    if (target_it == lobby.members.end()) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kUserNotInLobby,
                               request_id);
        return;
    }

    const bool was_bot = target_it->is_bot;

    uint32_t lobby_id = lobby.id;
    bool lobby_still_exists = RemoveMember(lobby_id, username, false, request_id);


    if (lobby_still_exists) {
        Lobby* remaining = GetLobbyById(lobby_id);
        if (!remaining) return;
        // The targeted removal is authoritative: re-derive bot_count from the
        // members that actually remain so drift (e.g. a prior bot takeover)
        // self-heals and LIFO reconciliation can no longer drop a different bot.
        if (was_bot) {
            remaining->settings.bot_count = static_cast<int>(
                std::ranges::count_if(remaining->members, [](const LobbyMember& member) {
                    return member.is_bot;
                }));
        }
        remaining->SyncBots(rng_);
        broadcaster_.SendSuccess(ctx.socket, ctx.op_code, request_id);
        BroadcastUpdate(*remaining);
    }
}

/**
 * @brief Parses room modification payloads and adjusts internal structures on mutations.
 * @param ctx Payload context wrapping request sockets and raw buffers.
 * @param message Document declaration holding updated setting keys.
 */
void LobbyController::HandleUpdateSettings(WsContext ctx, const json& message) {
    const std::string& code       = ctx.socket_data->lobby_code;
    const std::string& request_id = ws::GetOr<std::string>(message, "request_id", "");

    Lobby* lobby_ptr = GetLobbyByCode(code);
    if (!lobby_ptr) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kLobbyNotFound,
                               request_id);
        return;
    }
    Lobby& lobby = *lobby_ptr;

    if (ctx.socket_data->username != lobby.host) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kNotHost, request_id);
        return;
    }

    // INFO: Every change is built on copies and committed at the end, so a
    //       frame that fails validation or deserialization leaves the lobby
    //       untouched instead of half-applied.
    std::optional<std::string> new_name;
    if (message.contains("name")) {
        const json& name_value = message["name"];
        if (!name_value.is_string() || name_value.get_ref<const std::string&>().empty() ||
            name_value.get_ref<const std::string&>().size() >
                static_cast<size_t>(contract::kLobbyNameMax)) {
            broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                                   request_id, "invalid lobby name");
            return;
        }
        new_name = name_value.get<std::string>();
    }

    LobbySettings new_settings = lobby.settings;
    // INFO: A `deck_id` selects a whole snapshot at once (mods + cards +
    //       settings). Resolve it against the mods folder before the generic
    //       merge; an empty string clears the selection (freestyle, dev only).
    if (message.contains("deck_id")) {
        if (!message["deck_id"].is_string()) {
            broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                                   request_id, "invalid deck_id");
            return;
        }
        const std::string deck_id = message["deck_id"].get<std::string>();
        if (deck_id.empty()) {
            if (!match::modload::IsDevContentAllowed()) {
                broadcaster_.SendError(
                    ctx.socket, ctx.op_code,
                    contract::ErrorCode::kInvalidPayload, request_id,
                    "a deck is required");
                return;
            }
            new_settings.deck = json::object();
        } else {
            const std::shared_ptr<const ModsSnapshot> snapshot = HttpModsSnapshot();
            if (snapshot->Mods().fatal()) {
                broadcaster_.SendError(
                    ctx.socket, ctx.op_code,
                    contract::ErrorCode::kInternalError, request_id);
                return;
            }
            if (!ApplyDeckSnapshot(new_settings, snapshot->Mods().mods, deck_id)) {
                broadcaster_.SendError(
                    ctx.socket, ctx.op_code,
                    contract::ErrorCode::kInvalidPayload, request_id,
                    "unknown deck: " + deck_id);
                return;
            }
            // INFO: a deck snapshot carries its own mod list. Check it here so
            //       a deck cannot enable a rule set the host does not own.
            const std::vector<std::string> available = AvailableModsFor(lobby);
            const auto deck_mods = new_settings.deck.find("mods");
            if (deck_mods != new_settings.deck.end() && deck_mods->is_array()) {
                for (const auto& value : *deck_mods) {
                    if (!value.is_string()) continue;
                    const std::string mod = value.get<std::string>();
                    if (!std::ranges::contains(available, mod)) {
                        broadcaster_.SendError(
                            ctx.socket, ctx.op_code,
                            contract::ErrorCode::kRuleNotOwned, request_id, mod);
                        return;
                    }
                }
            }
        }
    }

    const int old_bot_count = lobby.settings.bot_count;
    const int old_max_players = lobby.settings.max_players;

    // INFO: Strip envelope fields then apply the patch. Fields not present
    //       in the message are left unchanged; unknown fields are ignored by
    //       nlohmann when deserializing back into LobbySettings, so the
    //       struct is always correct.
    json patch = message;
    patch.erase("action");
    patch.erase("request_id");
    patch.erase("deck_id");
    // INFO: the deck snapshot is server-authored (see `deck_id` above); a raw
    //       `deck` patch would bypass the catalogue and the prod freestyle gate.
    patch.erase("deck");
    patch.erase("name");  // name lives on Lobby, not LobbySettings
    // INFO: server-authored: only selection sets it, and an inline change
    //       below clears it (design D8).
    patch.erase("saved_deck_uid");

    // INFO: `deck_settings` edits the selected snapshot's typed bag. Every key
    //       must be a lobby-visible integer setting of a mod of the deck, and
    //       the value is clamped into the declared range, so a client cannot
    //       write a value the mod never offered.
    if (message.contains("deck_settings")) {
        const json& requested = message["deck_settings"];
        if (!requested.is_object()) {
            broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                                   request_id, "invalid deck_settings");
            return;
        }
        const std::shared_ptr<const ModsSnapshot> snapshot = HttpModsSnapshot();
        const auto deck_mods = new_settings.deck.find("mods");
        json bag = new_settings.deck.value("settings", json::object());
        for (auto entry = requested.begin(); entry != requested.end(); ++entry) {
            const match::modload::SettingDecl* decl = nullptr;
            if (deck_mods != new_settings.deck.end() && deck_mods->is_array()) {
                for (const auto& declaring : snapshot->Mods().mods) {
                    if (std::ranges::find(*deck_mods, json(declaring.manifest.id))
                        == deck_mods->end()) {
                        continue;
                    }
                    for (const auto& candidate : declaring.manifest.settings) {
                        if (candidate.lobby_visible && candidate.type == "int"
                            && declaring.manifest.id + ":" + candidate.id == entry.key()) {
                            decl = &candidate;
                        }
                    }
                }
            }
            if (decl == nullptr || !entry.value().is_number_integer()) {
                broadcaster_.SendError(ctx.socket, ctx.op_code,
                                       contract::ErrorCode::kInvalidPayload, request_id,
                                       "invalid deck setting: " + entry.key());
                return;
            }
            bag[entry.key()] =
                match::modload::ClampSettingValue(*decl, entry.value().get<std::int64_t>());
        }
        new_settings.deck["settings"] = std::move(bag);
    }
    patch.erase("deck_settings");

    json current_settings = new_settings;
    current_settings.merge_patch(patch);
    try {
        new_settings = current_settings.get<LobbySettings>();
    } catch (const json::exception&) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                               request_id, "invalid settings");
        return;
    }
    new_settings.Sanitize(absolute_max_lobby_members_);
    if (!new_settings.CanDeal()) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               kDealRefusal);
        return;
    }

    // INFO: only the host gates rule use. A joiner never needs to own the
    //       enabled rule sets; the match runs them for everyone.
    const std::vector<std::string> available = AvailableModsFor(lobby);
    for (const std::string& mod : new_settings.active_mods) {
        if (!std::ranges::contains(available, mod)) {
            broadcaster_.SendError(ctx.socket, ctx.op_code,
                                   contract::ErrorCode::kRuleNotOwned,
                                   request_id, mod);
            return;
        }
    }

    if (lobby.session != nullptr &&
        (lobby.settings.creative != new_settings.creative ||
         lobby.settings.scene != new_settings.scene)) {
        // WARN: creative lock drops late flips after session starts.
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kMatchAlreadyStarted,
                               request_id, "creative is locked after start");
        return;
    }

    // INFO: a change to the deck or its mods makes this an inline
    //       configuration, so it is no longer the selected saved deck.
    if (new_settings.deck != lobby.settings.deck
        || new_settings.active_mods != lobby.settings.active_mods) {
        new_settings.saved_deck_uid.reset();
    }

    lobby.settings = std::move(new_settings);
    if (new_name) lobby.name = std::move(*new_name);

    lobby.ClampBotCountToCapacity();
    if (old_bot_count != lobby.settings.bot_count ||
        old_max_players != lobby.settings.max_players) {
        lobby.SyncBots(rng_);
    }

    broadcaster_.SendSuccess(ctx.socket, uWS::OpCode::TEXT, request_id);
    BroadcastUpdate(lobby);
}

void LobbyController::HandleSelectDeck(WsContext ctx, const json& message) {
    const std::string& code       = ctx.socket_data->lobby_code;
    const std::string& request_id = ws::GetOr<std::string>(message, "request_id", "");

    // INFO: the generated payload reads deck_id with get<int>, which truncates
    //       1.5 to 1. A fractional id must be refused, not rounded.
    if (message.contains("deck_id") && !message["deck_id"].is_number_integer()) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               "deck_id must be an integer");
        return;
    }
    if (!AuthService::IsFullMember(ctx.socket_data->username)) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               "a verified account is required");
        return;
    }

    Lobby* lobby_ptr = GetLobbyByCode(code);
    if (!lobby_ptr) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kLobbyNotFound, request_id);
        return;
    }
    Lobby& lobby = *lobby_ptr;
    // INFO: the deck shapes the match, so it is part of the frozen start
    //       state: changing it mid-match would desync the clients.
    if (lobby.session != nullptr) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kMatchAlreadyStarted, request_id);
        return;
    }
    if (ctx.socket_data->username != lobby.host) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kNotHost, request_id);
        return;
    }
    if (deck_store_ == nullptr) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInternalError, request_id);
        return;
    }
    auto payload = ws::ParsePayload<ws::LobbySelectDeckPayload>(message);
    if (!payload) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id);
        return;
    }

    // INFO: visibility comes first, so a hidden deck answers exactly like a
    //       missing one (design D13). A guest resolves as viewer 0 and sees
    //       only public decks.
    const int viewer_id = UserIdFor(ctx.socket_data->username).value_or(0);
    auto deck = deck_store_->Get(payload->deck_id, viewer_id);
    if (!deck) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kDeckNotFound, request_id);
        return;
    }

    // INFO: one member who can supply a mod is enough (design D6). A missing
    //       id is an invalid payload with the list, never a silent drop.
    const auto available = uni::decks::UnionAvailability(
        *deck, MemberAvailableMods(lobby));
    if (!available.ok) {
        broadcaster_.SendError(
            ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
            request_id, "mod not available: " + JoinIds(available.missing_mods));
        return;
    }

    auto resolved = ResolveSavedDeck(lobby, *deck);
    if (!resolved) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               resolved.error().message);
        return;
    }

    // INFO: only the deck configuration changes. Mode, ranked, publicity and
    //       the turn limit are lobby choices and are never copied from a deck
    //       (design D2).
    LobbySettings next = lobby.settings;
    next.deck          = resolved->snapshot;
    next.active_mods   = resolved->active_mods;
    next.saved_deck_uid = deck->id;
    if (!next.CanDeal()) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               kDealRefusal);
        return;
    }
    lobby.settings = std::move(next);

    broadcaster_.SendSuccess(ctx.socket, ctx.op_code, request_id);
    BroadcastUpdate(lobby);
}

void LobbyController::HandleApplyDeck(WsContext ctx, const json& message) {
    const std::string& code       = ctx.socket_data->lobby_code;
    const std::string& request_id = ws::GetOr<std::string>(message, "request_id", "");
    if (!AuthService::IsFullMember(ctx.socket_data->username)) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               "a verified account is required");
        return;
    }

    Lobby* lobby_ptr = GetLobbyByCode(code);
    if (!lobby_ptr) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kLobbyNotFound, request_id);
        return;
    }
    Lobby& lobby = *lobby_ptr;
    // INFO: the deck shapes the match, so it is part of the frozen start
    //       state: changing it mid-match would desync the clients.
    if (lobby.session != nullptr) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kMatchAlreadyStarted, request_id);
        return;
    }
    if (ctx.socket_data->username != lobby.host) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kNotHost, request_id);
        return;
    }

    auto payload = ws::ParsePayload<ws::LobbyApplyDeckPayload>(message);
    if (!payload) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id);
        return;
    }

    // INFO: the generated struct cannot carry an open object, so the
    //       overrides bag is read from the raw message.
    const std::optional<json> overrides = RawDeckOverrides(message);
    if (!overrides) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id);
        return;
    }

    uni::decks::DeckRow deck;
    deck.base_deck = payload->base_deck;
    deck.mods      = payload->mods;
    deck.overrides = *overrides;

    // INFO: one member who can supply a mod is enough (design D6); a missing
    //       id is an invalid payload with the list, never a silent drop.
    const auto available = uni::decks::UnionAvailability(
        deck, MemberAvailableMods(lobby));
    if (!available.ok) {
        broadcaster_.SendError(
            ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
            request_id, "mod not available: " + JoinIds(available.missing_mods));
        return;
    }

    // INFO: resolve before the settings are touched, so a base deck, card
    //       kind, setting or the card limit that fails here leaves the lobby
    //       unchanged. Only a non-official id is staged for the resolve.
    auto resolved = ResolveSavedDeck(lobby, deck);
    if (!resolved) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               resolved.error().message);
        return;
    }

    // INFO: an inline configuration is never a saved deck (design D8), and
    //       mode, ranked, publicity and the turn limit stay lobby choices
    //       (design D2).
    LobbySettings next   = lobby.settings;
    next.deck            = resolved->snapshot;
    next.active_mods     = resolved->active_mods;
    next.saved_deck_uid.reset();
    if (!next.CanDeal()) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               kDealRefusal);
        return;
    }
    lobby.settings = std::move(next);

    broadcaster_.SendSuccess(ctx.socket, ctx.op_code, request_id);
    BroadcastUpdate(lobby);
}

void LobbyController::HandleClearDeck(WsContext ctx, const json& message) {
    const std::string& code       = ctx.socket_data->lobby_code;
    const std::string& request_id = ws::GetOr<std::string>(message, "request_id", "");

    Lobby* lobby_ptr = GetLobbyByCode(code);
    if (!lobby_ptr) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kLobbyNotFound, request_id);
        return;
    }
    Lobby& lobby = *lobby_ptr;
    // INFO: the deck shapes the match, so it is part of the frozen start
    //       state: changing it mid-match would desync the clients.
    if (lobby.session != nullptr) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kMatchAlreadyStarted, request_id);
        return;
    }
    if (ctx.socket_data->username != lobby.host) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kNotHost, request_id);
        return;
    }
    // INFO: clears to freestyle, the same dev-only state as an empty deck_id.
    if (!match::modload::IsDevContentAllowed()) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               "a deck is required");
        return;
    }

    lobby.settings.deck = json::object();
    lobby.settings.saved_deck_uid.reset();
    broadcaster_.SendSuccess(ctx.socket, ctx.op_code, request_id);
    BroadcastUpdate(lobby);
}

void LobbyController::HandleSaveDeck(WsContext ctx, const json& message) {
    const std::string& code       = ctx.socket_data->lobby_code;
    const std::string& request_id = ws::GetOr<std::string>(message, "request_id", "");
    if (!AuthService::IsFullMember(ctx.socket_data->username)) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               "a verified account is required");
        return;
    }

    Lobby* lobby_ptr = GetLobbyByCode(code);
    if (!lobby_ptr) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kLobbyNotFound, request_id);
        return;
    }
    if (deck_store_ == nullptr) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInternalError, request_id);
        return;
    }
    auto payload = ws::ParsePayload<ws::LobbySaveDeckPayload>(message);
    if (!payload) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id);
        return;
    }
    auto owner = UserIdFor(ctx.socket_data->username);
    if (!owner) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               "saving a deck needs a registered account");
        return;
    }

    auto source = LobbyDeckRow(*lobby_ptr);
    if (!source) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               source.error().message);
        return;
    }
    uni::decks::DeckRow deck = *source;
    deck.name        = payload->name;
    deck.description = payload->description.value_or("");
    deck.visibility  = "private";

    // INFO: the saver must own every mod the configuration needs, even when
    //       another member can supply it for the match (design D7).
    const auto available = uni::decks::Availability(
        deck, OwnAvailableMods(ctx.socket_data->username));
    if (!available.ok) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kRuleNotOwned, request_id,
                               JoinIds(available.missing_mods));
        return;
    }
    // INFO: resolve the rebuilt row before it is stored, so the base deck and
    //       the card limit (design D12) are enforced on save as well.
    if (auto resolved = ResolveSavedDeck(*lobby_ptr, deck); !resolved) {
        broadcaster_.SendError(ctx.socket, ctx.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               resolved.error().message);
        return;
    }

    auto created = deck_store_->Create(*owner, deck);
    if (!created) {
        const bool full = created.error().code == Error::Code::kConflict;
        broadcaster_.SendError(
            ctx.socket, ctx.op_code,
            full ? contract::ErrorCode::kInvalidPayload
                 : contract::ErrorCode::kInternalError,
            request_id, created.error().message);
        return;
    }
    broadcaster_.SendSuccess(ctx.socket, ctx.op_code, request_id,
                             json{{"deck_id", *created}});
}

/**
 * @brief Flips the caller's own ready state and broadcasts the updated lobby.
 * @param context Caller's socket/session context.
 * @param message Incoming lobby_toggle_ready payload.
 */
void LobbyController::HandleToggleReady(WsContext context, const nlohmann::json& message) {
    const std::string& code       = context.socket_data->lobby_code;
    const std::string& request_id = ws::GetOr<std::string>(message, "request_id", "");

    Lobby* lobby_ptr = GetLobbyByCode(code);
    if (!lobby_ptr) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kLobbyNotFound, request_id);
        return;
    }
    Lobby& lobby = *lobby_ptr;

    for (auto& member : lobby.members) {
        if (member.username == context.socket_data->username) {
            member.is_ready = !member.is_ready;
            break;
        }
    }

    BroadcastUpdate(lobby);
    broadcaster_.SendSuccess(context.socket, context.op_code, request_id);
}

/**
 * @brief Commits initialization arrays instantiating a fresh active MatchInstance environment.
 * @param context Payload context wrapping request sockets and raw buffers.
 * @param message Structured message parameter data from client frames.
 */
void LobbyController::HandleStartGame(WsContext context, const nlohmann::json& message) {
    const std::string& code       = context.socket_data->lobby_code;
    const std::string& request_id = ws::GetOr<std::string>(message, "request_id", "");

    Lobby* lobby_ptr = GetLobbyByCode(code);
    if (!lobby_ptr) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kLobbyNotFound, request_id);
        return;
    }
    Lobby& lobby = *lobby_ptr;

    if (lobby.host != context.socket_data->username) {
        broadcaster_.SendError(context.socket, context.op_code, contract::ErrorCode::kNotHost,
                               request_id);
        return;
    }

    if (lobby.session != nullptr) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kMatchAlreadyStarted, request_id);
        return;
    }

    if (!lobby.settings.CanDeal()) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               kDealRefusal);
        return;
    }

    if (lobby.members.size() < 2) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kNotEnoughPlayers, request_id);
        return;
    }

    // INFO: a spectator holds a seat-less member row. Counting it here let a
    //       lingering spectator block every future start: the gate waited for
    //       a "ready" flag a spectator has no reason to set.
    const bool everyone_ready = std::ranges::all_of(lobby.members, [](const LobbyMember& m) {
        return m.is_bot || m.is_ready || m.seat_index == -1;
    });
    if (!everyone_ready) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kNotEnoughReady, request_id);
        return;
    }

    // Clears the is_spectator flag left over from an earlier spectator toggle
    // (match_controller.cpp only reads it). Only seated members are reset;
    // voluntary spectators (seat_index == -1, joined mid-match) stay spectators.
    for (auto& lobby_member : lobby.members) {
        if (lobby_member.seat_index != -1) {
            lobby_member.is_spectator = false;
        }
    }

    // Tell clients the flags changed. The match-state broadcast alone cannot,
    // since is_spectator lives only on the lobby member; without this a client
    // caches is_spectator=true from the previous match and stays pinned in
    // spectator view even after being seated in the new one.
    BroadcastUpdate(lobby);

    // INFO: Swap: the assembled `match::server::MatchSession` is the sole
    //       match owner. A scan or assembly failure aborts the start (there is
    //       no legacy fallback) and is reported as an internal error.
    lobby.session.reset();
    lobby.staging.reset();

    // INFO: fail-closed rule gate: a lobby may hold a stale setting from before
    //       an ownership change, so recheck the live settings and the selected
    //       deck before any content is staged for this match.
    const std::vector<std::string> available = AvailableModsFor(lobby);
    auto reject_unowned = [&](const std::string& mod) {
        Logger::Error("[Lobby] Start failed: rule set not owned for mod '",
                      mod, "'");
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kRuleNotOwned, request_id,
                               mod);
    };
    for (const std::string& mod : lobby.settings.active_mods) {
        if (!std::ranges::contains(available, mod)) {
            reject_unowned(mod);
            return;
        }
    }
    const auto deck_mods = lobby.settings.deck.find("mods");
    if (deck_mods != lobby.settings.deck.end() && deck_mods->is_array()) {
        for (const auto& value : *deck_mods) {
            if (!value.is_string()) continue;
            const std::string mod = value.get<std::string>();
            if (!std::ranges::contains(available, mod)) {
                reject_unowned(mod);
                return;
            }
        }
    }

    // INFO: the card limit may have tightened since selection, so re-check it
    //       at the match boundary. A refusal keeps the lobby open.
    const int card_limit  = uni::decks::DeckCardLimit();
    const int total_cards = lobby.settings.DeckSize();
    if (total_cards > card_limit) {
        const std::string detail = "deck has " + std::to_string(total_cards)
                                 + " cards; the limit is "
                                 + std::to_string(card_limit);
        Logger::Error("[Lobby] Start failed: ", detail);
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidPayload, request_id,
                               detail);
        return;
    }

    match::modload::LoadResult off_path_loaded;
    // INFO: the lease is local until the session exists. A failure anywhere
    //       below returns without handing a private set to the lobby.
    match::modload::StagingLease staging;
    const match::modload::LoadResult* loaded = nullptr;
    if (mod_cache_ != nullptr) {
        // INFO: stage the union the seated members can use. The cache key is
        //       the sorted `id@source_hash` list, so a second match with the
        //       same content does no scan and no decrypt.
        auto acquired = mod_cache_->AcquireUnion(
            LobbyViewers(lobby), lobby.host, RequiredModIds(lobby.settings));
        if (!acquired) {
            Logger::Error("[Lobby] Start failed: cannot stage the mod set (",
                          acquired.error().message, ")");
            const bool unavailable =
                acquired.error().code == Error::Code::kInvalidInput;
            broadcaster_.SendError(
                context.socket, context.op_code,
                unavailable ? contract::ErrorCode::kInvalidPayload
                            : contract::ErrorCode::kInternalError,
                request_id, acquired.error().message);
            return;
        }
        staging = std::move(*acquired);
        loaded = &staging->loaded;
    } else {
        off_path_loaded = ScanAndValidateMods();
        loaded = &off_path_loaded;
    }
    if (loaded->fatal()) {
        Logger::Error("[Lobby] Start failed: mods root unreadable for '",
                      mods_root_, "'");
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInternalError, request_id);
        return;
    }

    match::modload::DeckDef deck_def;
    if (DeckSnapshotHasCards(lobby.settings.deck)) {
        deck_def = DeckDefFromSnapshot(lobby.settings.deck);
    } else {
        std::string deck_error;
        deck_def =
            ExpandFreestyleDeck(loaded->mods, lobby.settings, deck_error);
        if (!deck_error.empty()) {
            Logger::Error("[Lobby] Start failed: ", deck_error);
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload,
                                   request_id, deck_error);
            return;
        }
    }
    if (deck_def.mods.empty()) deck_def.mods.push_back("uni");
    AppendActiveMods(deck_def, lobby.settings);

    // INFO: fail closed at the match boundary: every mod the deck
    //       requires must be present and valid, otherwise a mod that failed
    //       validation would be silently dropped from the match.
    for (const auto& required : deck_def.mods) {
        if (!HasLoadedMod(loaded->mods, required)) {
            Logger::Error("[Lobby] Start failed: deck requires unavailable mod '",
                          required, "'");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload,
                                   request_id,
                                   "deck requires unavailable mod: " + required);
            return;
        }
    }

    const auto active_mods = ActiveModSet(loaded->mods, deck_def.mods);

    // INFO: cross-mod checks for the actual selected set. A mod whose
    //       `requires` names an inactive mod must stop the start; a mutation
    //       conflict is reported as a warning (spec §5.11/§5.14).
    const match::modload::SemanticValidator set_validator(
        Env::Get("UNI_SCHEMA_DIR", "contract/schemas"));
    const match::modload::SemanticValidator::SetValidation set_report =
        set_validator.ValidateMatchSetChecks(*active_mods, deck_def);
    if (!set_report.errors.empty()) {
        const match::modload::LoadError& first = set_report.errors.front();
        Logger::Error("[Lobby] Start failed: ", first.check, " ",
                      first.message);
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidPayload,
                               request_id, first.message);
        return;
    }
    for (const match::modload::LoadWarning& warning : set_report.warnings) {
        Logger::Warn("[Lobby] mod warning: ", warning.check, " ",
                     warning.message);
    }

    match::engine::MatchAssemblyOptions options;

    std::vector<const LobbyMember*> seated;
    for (const auto& member : lobby.members) {
        if (member.seat_index >= 0) seated.push_back(&member);
    }
    std::ranges::sort(seated, {}, &LobbyMember::seat_index);
    for (const LobbyMember* member : seated) {
        options.players.push_back({member->username, member->is_bot,
                                   member->is_connected,
                                   member->is_ready,
                                   member->loadout});
    }
    // INFO: the race target is resolved once from the seats filled now.
    if (lobby.settings.mode == "race") {
        options.race_target = static_cast<uint32_t>(
            lobby.settings.RaceTarget(static_cast<int>(seated.size())));
    }

    std::string content_error;
    const std::shared_ptr<const match::engine::AssemblyContent> content =
        ActiveAssemblyContent(*active_mods, deck_def, content_error);
    if (content == nullptr) {
        Logger::Error("[Lobby] Start failed: prepare content (", content_error,
                      ")");
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInternalError, request_id);
        return;
    }

    match::engine::AssemblyResult assembly =
        match::engine::MatchAssembler::Assemble(content, deck_def, options);
    if (!assembly.ok()) {
        Logger::Error("[Lobby] Start failed: assembly error (",
                      assembly.error->check, "): ", assembly.error->message);
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInternalError, request_id);
        return;
    }

    auto engine = std::make_unique<match::engine::MatchInstance>(
        std::move(assembly.assembly));

    match::server::MatchSession::SocketMap sockets;
    for (const LobbyMember* member : seated) {
        if (!member->is_connected || member->socket == nullptr) {
            continue;
        }
        sockets[member->username] = member->socket;
    }

    lobby.session = std::make_unique<match::server::MatchSession>(
        std::move(engine), active_mods, std::move(sockets));
    // INFO: only a session that exists may own the staged set; every failed
    //       start above returned before this line.
    lobby.staging = std::move(staging);
    lobby.match_id =
        "match_" + Lobby::GenerateInviteCode() + Lobby::GenerateInviteCode();
    for (const LobbyMember* member : seated) {
        lobby.session->SetSeatPrivacy(member->username, member->privacy_mode);
    }
    if (lobby.settings.creative) {
        lobby.session->SetDirector(lobby.host, true);
    }
    if (lobby.settings.creative && !lobby.settings.scene.empty()) {
        if (!match::modload::IsDevContentAllowed()) {
            lobby.session.reset();
            lobby.staging.reset();
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_id,
                                   "scenes are dev-only");
            return;
        }
        // INFO: the scene name becomes part of a path; reject anything that is
        //       not a plain stem before opening a file.
        if (!match::server::MatchSession::IsValidSceneName(lobby.settings.scene)) {
            lobby.session.reset();
            lobby.staging.reset();
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_id,
                                   "invalid scene name");
            return;
        }
        const std::string scenes_dir = Env::Get("UNI_SCENES_DIR", "scenes");
        std::ifstream scene_file(scenes_dir + "/" + lobby.settings.scene + ".json");
        nlohmann::json scene = nlohmann::json::object();
        bool scene_ok = scene_file.good();
        if (scene_ok) {
            try {
                scene_file >> scene;
            } catch (const nlohmann::json::exception&) {
                scene_ok = false;
            }
        }
        std::map<std::string, nlohmann::json> scene_intents;
        if (!scene_ok ||
            !lobby.session->ApplyScene(scene, &scene_intents)) {
            lobby.session.reset();
            lobby.staging.reset();
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_id,
                                   "unknown scene");
            return;
        }
        lobby.session->SetSceneIntents(std::move(scene_intents));
    }

    for (auto& cb : on_game_started_) cb(&lobby);

    Logger::Info("[Lobby] Match started by host '", lobby.host, "' in lobby ", lobby.id);

    lobby.session->EmitEvents(broadcaster_);
    lobby.session->BroadcastSnapshot(broadcaster_);

    broadcaster_.SendSuccess(context.socket, uWS::OpCode::TEXT, request_id);
}

/**
 * @brief Encodes the current room roster status flags into a compact JSON array template.
 * @param lobby The targeted room reference evaluated.
 * @return json The serialized list array.
 */
json LobbyController::MemberListJson(const Lobby& lobby) {
    json arr = json::array();
    for (const auto& m : lobby.members) {
        arr.push_back({
            {"username",  m.username},
            {"is_connected", m.is_connected},
            {"is_host",   m.username == lobby.host},
            {"is_bot", m.is_bot},
            {"seat_index", m.seat_index},
            {"is_ready", m.is_bot || m.is_ready},
            {"is_spectator", m.is_spectator},
            {"privacy_mode", m.privacy_mode},
            {"loadout", m.loadout}
        });
    }
    return arr;
}

/**
 * @brief Blasts generalized configuration status changes down to all users currently subscribed to the room thread.
 * @param lobby Targeted state structure tracking information.
 */
void LobbyController::SendMatchStateToSocket(const Lobby& lobby, AppWebSocket* ws,
                                              const std::string& username,
                                              uWS::OpCode op_code) const {
    if (!lobby.session) return;
    // INFO: the view snapshot owns per-recipient filtering and the pending
    //       prompt; `op_code` is retained for signature parity but the
    //       transport wrapper always emits TEXT.
    (void)op_code;

    const LobbyMember* member = lobby.FindMember(username);
    const bool is_spectator = (member != nullptr) && member->is_spectator;
    lobby.session->SendSnapshot(broadcaster_, ws, username, is_spectator);
}

void LobbyController::BroadcastUpdate(const Lobby& lobby) const {
    auto notification = MakeResponse(ws::ServerAction::kLobbyUpdated);
    notification["lobby"] = json{
        {"name", lobby.name},
        {"host", lobby.host},
        {"invite_code", lobby.invite_code},
        {"members", MemberListJson(lobby)},
        {"settings", lobby.settings}
    };

    broadcaster_.Publish("lobby_" + lobby.invite_code, notification.dump(), uWS::OpCode::TEXT);
}

void LobbyController::BroadcastLoadoutChanged(const std::string& username,
                                              const nlohmann::json& loadout) {
    Lobby* lobby = FindLobbyForUser(username);
    if (lobby == nullptr) return;

    LobbyMember* member = lobby->FindMember(username);
    if (member == nullptr) return;
    member->loadout = loadout;

    auto notification = MakeResponse(ws::ServerAction::kLoadoutChanged);
    notification["username"] = username;
    notification["loadout"] = loadout;

    broadcaster_.Publish("lobby_" + lobby->invite_code, notification.dump(),
                         uWS::OpCode::TEXT);
}

/**
 * @brief Removes an active member and handles hot-swapping logic or graceful database saving.
 * @param lobby_id Unique internal numerical tracker identifying the instance folder.
 * @param username String literal targeting unique tracking tag of the client entity.
 * @param explicit_leave True if the action represents an intentional exit command.
 * @param request_id Contextual callback tracker for matching active frontend promises.
 * @return true If the lobby survived the removal mutation.
 */
bool LobbyController::RemoveMember(uint32_t lobby_id, const std::string& username,
                                   bool explicit_leave, const std::string& request_id,
                                   PerSocketData* self_sd) {
    auto it = lobbies_.find(lobby_id);
    if (it == lobbies_.end()) return false;

    Lobby& lobby = it->second;

    MemberRemovalResult result = lobby.RemoveMember(username, rng_);

    if (result.found) {
        presence_.ClearUserLobby(username);

        if (result.was_connected && result.socket) {
            PerSocketData* sd = self_sd ? self_sd : result.socket->getUserData();
            if (sd) {
                sd->lobby_code.clear();
                sd->lobby_id = 0;
            }

            std::string topic = "lobby_" + lobby.invite_code;
            broadcaster_.Unsubscribe(result.socket, topic);

            json response;
            if (explicit_leave) {
                response = MakeResponse(ws::ServerAction::kLobbyLeft, request_id);
            } else {
                response = MakeResponse(ws::ServerAction::kLobbyEvicted);
                response["reason"] = "Kicked by host";
            }
            broadcaster_.Send(result.socket, response.dump(), uWS::OpCode::TEXT);
        }

        // INFO: an explicit leave / kick during the loading barrier counts the
        //       seat as loaded so the survivors do not wait out the `ready_`
        //       timeout. The bot-replacement path has
        //       already renamed and cleared the pending entry, so drive the
        //       hook off the barrier's completion, not MarkSeatReady's return.
        //       The abort path tears the session down instead.
        if (lobby.session &&
            result.match_outcome != MemberRemovalOutcome::kMatchAborted) {
            lobby.session->MarkSeatReady(result.old_username, broadcaster_);
            if (lobby.session->ReadyBarrierComplete()) {
                for (auto& cb : on_match_seat_disconnected_) cb(&lobby);
            }
        }

        switch (result.match_outcome) {
            case MemberRemovalOutcome::kMatchAborted: {
                Logger::Info("[Match] Human '", result.old_username,
                             "' quit. Aborting match.");

                json game_over_payload = ws::MakeResponse(ws::ServerAction::kMatchOver);
                game_over_payload["winner"] = "";
                game_over_payload["reason"] =
                    "A player left. Match aborted.";

                for (const auto& m : lobby.members) {
                    if (m.is_connected && m.socket && m.username != result.old_username) {
                        broadcaster_.Send(m.socket, game_over_payload.dump(), uWS::OpCode::TEXT);
                    }
                }

                // INFO: Persist the abort before the session is
                //       released (no winner: ledger rows only).
                RecordMatchAborted(lobby);
                CancelMatchTimers(lobby.id);
                lobby.session.reset();
                lobby.staging.reset();
                lobby.match_id.clear();
                break;
            }
            case MemberRemovalOutcome::kPlayerReplacedByBot:
                Logger::Info("[Match] Human '", result.old_username,
                             "' evicted mid-game. Replaced by ", result.new_bot_name);
                if (result.was_their_turn) for (auto& cb : on_player_replaced_) cb(&lobby);
                break;
            case MemberRemovalOutcome::kPlayerDroppedFromEngine:
                Logger::Info("[Match] Human '", result.old_username,
                             "' evicted mid-game. Dropped from engine.");
                if (result.was_their_turn) for (auto& cb : on_player_replaced_) cb(&lobby);
                break;
            case MemberRemovalOutcome::kMatchUnaffected:
                break;
        }

        CheckMatchIntegrity(lobby);
    }

    bool has_humans = std::ranges::any_of(lobby.members, [](const LobbyMember& m) {
        return !m.is_bot;
    });

    if (!has_humans) {
        const std::string invite_code = lobby.invite_code;
        code_to_id_.erase(invite_code);
        lobbies_.erase(it);
        for (auto& cb : on_lobby_destroyed_) cb(invite_code);
        Logger::Log("[Lobby] Destroyed lobby ", lobby_id, " (no humans left)");
        return false;
    }

    // INFO: when a member leaves, the mods it made available and the items
    //       that depend on them must turn off with it. The union is rebuilt
    //       from the remaining seated members.
    if (result.found) {
        std::vector<std::string> reconciled = uni::lobby::Reconcile(
            lobby.settings.active_mods, AvailableModsFor(lobby));
        if (reconciled != lobby.settings.active_mods) {
            lobby.settings.active_mods = std::move(reconciled);
            BroadcastUpdate(lobby);
        }
    }
    return true;
}

/**
 * @brief Scans active registries matching connected users back into their hosted environment pointer.
 * @param username Unique std::string tracking key mapping current entity identity.
 * @return Lobby* Pointer to target lobby framework, or nullptr on map miss.
 */
Lobby* LobbyController::FindLobbyForUser(const std::string& username) {
    uint32_t lobby_id = presence_.GetUserLobbyId(username);
    if (lobby_id == 0) return nullptr;
    return GetLobbyById(lobby_id);
}

void LobbyController::HandleUserUpdatePrivacy(WsContext context, const nlohmann::json& message) {
    if (!context.socket_data) return;
    if (message.contains("privacy_mode") && !message["privacy_mode"].is_boolean()) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidPayload,
                               ws::GetOr<std::string>(message, "request_id", ""),
                               "privacy_mode must be a boolean");
        return;
    }
    bool privacy = ws::GetOr<bool>(message, "privacy_mode", false);
    if (context.socket_data->privacy_mode == privacy) return;
    context.socket_data->privacy_mode = privacy;
    const std::string& username = context.socket_data->username;
    // INFO: a guest has no row; SetPrivacyMode answered with an UPDATE attempt
    //       per frame. Keep the in-lobby flag for guests, skip the database.
    if (!username.starts_with("Guest#")) {
        if (auto saved = AuthService::SetPrivacyMode(username, privacy); !saved) {
            Logger::Warn("[Lobby] Privacy mode not saved for '", username,
                         "': ", saved.error().message);
        }
    }
    Lobby* lobby = GetLobbyById(context.socket_data->lobby_id);
    if (lobby) {
        LobbyMember* member = lobby->FindMember(username);
        if (member) {
            member->privacy_mode = privacy;
            if (lobby->session && !member->is_spectator) {
                lobby->session->SetSeatPrivacy(username, privacy);
            }
            BroadcastUpdate(*lobby);
        }
    }
}
