/**
 * @file match_controller.cpp
 * @brief Implementation of the MatchController routing active transaction frames to running match engines.
 */

#include "controllers/match_controller.hpp"
#include "match/server/bot_policy.hpp"
#include "match/server/match_session.hpp"
#include "match/view/view_util.hpp"
#include "common/lobby.hpp"
#include "common/ws.hpp"
#include "common/payloads.hpp"
#include "common/env.hpp"
#include "common/tick_metrics.hpp"
#include "logger.hpp"
#include <match/modload/mod_loader.hpp>
#include <App.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

using json = nlohmann::json;

namespace {

using match::server::MatchSession;

/**
 * INFO: a held window lasts 800 ms, so bots must decide inside it: they react
 *       on a short jitter that ends well before the hold does.
 */
constexpr int kBotHoldReactionMinMs = 150;
constexpr int kBotHoldReactionMaxMs = 600;

/**
 * @brief Resolve the players that must act right now, in priority order.
 *
 * A parked op-input prompt comes first (only its target may answer), then any
 * still-unanswered responder of an open response window, else the current-turn
 * player. Empty when nobody can act (match over / no current player).
 * @param session Live match session.
 * @return Usernames that must act, highest priority first.
 */
std::vector<std::string> PendingActors(const MatchSession& session) {
    std::vector<std::string> actors;
    const std::optional<json> pending = session.Engine().PendingInput();
    if (pending.has_value() && pending->is_object()) {
        const std::string target = match::view::ResolvePlayer(
            session.Engine(), pending->value("target", json()));
        if (!target.empty()) actors.push_back(target);
        return actors;
    }

    if (session.Engine().WindowOpen()) {
        const json window = session.Engine().ExportWindow();
        for (const json& responder :
             window.value("responders", json::array())) {
            if (!responder.is_string()) continue;
            const std::string name = responder.get<std::string>();
            bool responded = false;
            for (const json& response :
                 window.value("responses", json::array())) {
                if (response.value("player", std::string()) == name) {
                    responded = true;
                    break;
                }
            }
            if (!responded) actors.push_back(name);
        }
        return actors;
    }

    const std::string current = session.Engine().GetCurrentPlayerUsername();
    if (!current.empty()) actors.push_back(current);
    return actors;
}

/**
 * @brief True when `username` is bot-controlled or currently disconnected.
 *
 * Both cases are driven by the heuristic policy (no mid-game
 * engine removal, a disconnected seat is played by the bot).
 * @param lobby Target lobby holding the member bookkeeping.
 * @param username Member to classify.
 */
bool IsAutoActor(const Lobby& lobby, const std::string& username) {
    const LobbyMember* member = lobby.FindMember(username);
    if (member == nullptr) return false;
    return member->is_bot || !member->is_connected;
}

/**
 * @brief Milliseconds left on the clock the pending human actor races.
 *
 * A pending prompt uses its own deadline and a plain turn uses the turn
 * deadline; a window (or an unarmed clock) falls back to the full limit.
 * @param session Live match session.
 * @param time_limit_ms Lobby turn time limit.
 */
int64_t ActorTimeLeftMs(const MatchSession& session, int64_t time_limit_ms) {
    const match::engine::MatchInstance& engine = session.Engine();
    int64_t deadline_ms = 0;
    int64_t ceiling_ms = time_limit_ms;
    if (const std::optional<json> pending = engine.PendingInput()) {
        deadline_ms = pending->value("deadline_ms", int64_t{0});
        // INFO: a prompt's own duration already carries the draw grace.
        //       Clamping to the lobby limit would cut the AFK timer back to
        //       the original deadline and fire during the draw wait.
        ceiling_ms = std::max<int64_t>(
            time_limit_ms, pending->value("duration_ms", int64_t{0}));
    } else if (!engine.WindowOpen()) {
        deadline_ms = engine.CurrentTurnDeadlineMs();
    }
    if (deadline_ms == 0) return time_limit_ms;
    const int64_t now_ms = engine.Timers().Turn().Now();
    return std::clamp<int64_t>(deadline_ms - now_ms, 0, ceiling_ms);
}

/**
 * @brief Stable per-lobby, per-player bot seed (replay-deterministic).
 * @param lobby_id Numeric lobby id.
 * @param username Seat the policy decides for.
 */
uint64_t BotSeed(uint32_t lobby_id, const std::string& username) {
    uint64_t hash = 1469598103934665603ull;
    for (char c : username) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 1099511628211ull;
    }
    hash ^= static_cast<uint64_t>(lobby_id);
    return hash;
}

using uni::metrics::TickMetrics;

}  // namespace

/**
 * @brief Constructs the MatchController and binds the action router triggers to type-safe map strings.
 * @param router Reference to the hosting asynchronous web server infrastructure.
 * @param lobby_controller Reference to the central room lifecycle management engine.
 */
MatchController::MatchController(IActionRouter& router, IBroadcaster& broadcast,
                                 ITimerService& timers, ILobbyStore& lobby_store)
    : action_router_(router), broadcaster_(broadcast),
      timer_service_(timers), lobby_store_(lobby_store) {
    bot_instant_delay_ms_  = std::max(0, Env::GetInt("BOT_TURN_DELAY_MS", 1000));
    bot_wait_min_ms_       = std::max(0, Env::GetInt("BOT_WAIT_MIN_MS", 500));
    bot_wait_max_ms_       = std::max(bot_wait_min_ms_ + 1, Env::GetInt("BOT_WAIT_MAX_MS", 3500));
    Logger::Info("[Match] Bot instant delay: ", bot_instant_delay_ms_, "ms, wait spread: ",
                 bot_wait_min_ms_, "-", bot_wait_max_ms_, "ms");

    // INFO: pass-burst probe. The burst is the actions handled in one uWS
    //       loop pass: the router counts a client action, TurnScope counts a
    //       timer turn (bot, AFK, window tick). No action passes both, so
    //       none is counted twice. Whichever action opens the burst calls
    //       this closer once; an idle loop queues nothing and is never
    //       woken by the probe. The defer runs after the pass's handlers.
    if (uni::metrics::g_tick_metrics_enabled) {
        TickMetrics::Global().SetPassCloser([] {
            uWS::Loop::get()->defer([] {
                TickMetrics::Global().ClosePass(std::chrono::steady_clock::now());
            });
        });
    }

    // INFO: tick metric entry/exit pair. The router hands a message to the
    //       lambda below; the handler runs every send it causes before it
    //       returns, so the span from here to the return covers the whole
    //       action. Off: one branch, no clock read, no scope. The flag is
    //       the global set after Env::Load, never a namespace-scope read.
    const auto timed = [this](std::string_view kind, auto handler) {
        return [this, kind, handler](WsContext context, const json& message) {
            if (!uni::metrics::g_tick_metrics_enabled) {
                (this->*handler)(context, message);
                return true;
            }
            TickMetrics& metrics = TickMetrics::Global();
            TickMetrics::ActionScope scope(metrics, kind);
            const auto started = std::chrono::steady_clock::now();
            metrics.NoteActionInPass(started);
            (this->*handler)(context, message);
            metrics.RecordAction(
                kind, static_cast<uint64_t>(
                          std::chrono::duration_cast<std::chrono::microseconds>(
                              std::chrono::steady_clock::now() - started)
                              .count()));
            return true;
        };
    };

    action_router_.On(ws::ClientAction::kMatchPlayCard,
                      timed(ws::ClientAction::kMatchPlayCard, &MatchController::HandlePlayCard));

    action_router_.On(ws::ClientAction::kDirectorCommand,
                      timed(ws::ClientAction::kDirectorCommand,
                            &MatchController::HandleDirectorCommand));

    action_router_.On(ws::ClientAction::kMatchDrawCard,
                      timed(ws::ClientAction::kMatchDrawCard, &MatchController::HandleDrawCard));

    action_router_.On(ws::ClientAction::kMatchKeepDrawn,
                      timed(ws::ClientAction::kMatchKeepDrawn, &MatchController::HandleKeepDrawn));

    action_router_.On(ws::ClientAction::kMatchSubmitInput,
                      timed(ws::ClientAction::kMatchSubmitInput,
                            &MatchController::HandleProvideInput));

    // INFO: the prompt-response channel carries the same
    //       `{prompt_id, value}` pair as `match_submit_input`; both route
    //       through HandleProvideInput so the session sees one prompt path.
    action_router_.On(ws::ClientAction::kMatchPromptResponse,
                      timed(ws::ClientAction::kMatchPromptResponse,
                            &MatchController::HandleProvideInput));

    // INFO: The Pass button's wire route. A window response is
    //       either a pass (`pass: true`) or a card (`card_id`), both resolved
    //       by the session's window methods.
    action_router_.On(ws::ClientAction::kMatchWindowResponse,
                      timed(ws::ClientAction::kMatchWindowResponse,
                            &MatchController::HandleWindowResponse));

    // INFO: spectator_view carries which player a spectator is watching; the
    //       lobby-side member records it so the next snapshot's per-player
    //       spectator counts are accurate.
    action_router_.On(ws::ClientAction::kSpectatorView,
                      timed(ws::ClientAction::kSpectatorView,
                            &MatchController::HandleSpectatorView));

    action_router_.On(ws::ClientAction::kMatchClientReady,
                      timed(ws::ClientAction::kMatchClientReady,
                            &MatchController::HandleClientReady));

    action_router_.On(ws::ClientAction::kMatchSnapshotRequest,
                      timed(ws::ClientAction::kMatchSnapshotRequest,
                            &MatchController::HandleSnapshotRequest));

    lobby_store.OnGameStarted([this](Lobby* active_lobby) {
        if (active_lobby == nullptr || !active_lobby->session) return;
        // INFO: a new match starts with no inherited script: a queue left over
        //       from a previous match must not drive this one's bots.
        script_queues_->clear();
        // INFO: `defs` + `match_start` go out once, before any
        //       engine event; the turn driver then waits for every seated
        //       client to report loaded.
        active_lobby->session->EmitMatchStart(broadcaster_);
        active_lobby->session->BeginReadyBarrier(broadcaster_,
                                                    kReadyBarrierTimeoutMs);
        ArmReadyTimer(active_lobby);
        TryOpenReadyBarrier(active_lobby);
    });

    lobby_store.OnMatchSeatDisconnected([this](Lobby* active_lobby) {
        TryOpenReadyBarrier(active_lobby);
    });

    // INFO: a lobby can disappear while its Creative director paused it; the
    //       store only hands back the invite code, so the paused id mapping
    //       is what lets the controller drop the stale flag.
    lobby_store.OnLobbyDestroyed([this](const std::string& lobby_code) {
        const auto paused = paused_lobby_ids_by_code_.find(lobby_code);
        if (paused == paused_lobby_ids_by_code_.end()) return;
        paused_lobbies_.erase(paused->second);
        paused_lobby_ids_by_code_.erase(paused);
    });

    lobby_store.OnPlayerReplaced([this](Lobby* active_lobby) {
        OnTurnStarted(active_lobby);
        BroadcastMatchState(active_lobby);
    });

    lobby_store.OnMatchAborted([this](Lobby* lobby, const std::string& winner) {
        if (lobby == nullptr) return;
        // INFO: an aborted match is over; a Creative pause and any scripted
        //       bot queue must not leak into the next match in the same lobby.
        ClearLobbyPause(lobby);
        script_queues_->clear();
        if (lobby->members.empty()) return;
        const auto& member = lobby->members.front();
        if (!member.is_connected || !member.socket) return;
        json payload = ws::MakeResponse(ws::ServerAction::kMatchOver);
        payload["winner"] = winner;
        if (lobby->session) payload["payouts"] = lobby->session->Payouts();
        broadcaster_.Send(member.socket, payload.dump(), uWS::OpCode::TEXT);
    });

    Logger::Info("[Match] MatchController registered");
}

/**
 * @brief Intercepts explicit match transaction inputs, routing candidate card identifiers to the engine.
 * @param context Signaling packet metadata tracking incoming user sockets.
 * @param message JSON input structure carrying data properties.
 */
void MatchController::HandlePlayCard(WsContext context, const json& message) {
    Lobby* active_lobby = lobby_store_.GetLobbyById(context.socket_data->lobby_id);
    if (!active_lobby) {
        return;
    }

    std::string request_identifier = ws::GetOr<std::string>(message, "request_id", "");

    LobbyMember* member = active_lobby->FindMember(context.socket_data->username);
    if (member && member->is_spectator) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kSpectatorCannotAct, request_identifier);
        return;
    }

    // INFO: new-engine path. `card_id` carries the wire
    //       `CompactCardV2.bits`; the session resolves it to an entity.
    if (!active_lobby->session) {
        return;
    }

    if (!active_lobby->session->ReadyBarrierOpen()) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kCannotDraw,
                               request_identifier);
        return;
    }

    auto payload_res = ws::ParsePayload<ws::GamePlayCardPayload>(message);
    if (!payload_res) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidPayload,
                               request_identifier,
                               payload_res.error().message);
        return;
    }
    uint32_t card_bits = static_cast<uint32_t>(payload_res->card_id);

    if (!active_lobby->session->PlayCard(context.socket_data->username,
                                         card_bits)) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidMove,
                               request_identifier);
        return;
    }

    active_lobby->session->EmitEvents(broadcaster_);
    // INFO: Route the post-input broadcast through
    //       BroadcastMatchState so a human action that ends the match also
    //       notifies the lobby store (teardown + rematch allowed).
    // INFO: arm the incoming turn before the snapshot so `turn_deadline_ms`
    //       carries the fresh value (the advance emits it unarmed as 0).
    ClearTurnTimer(active_lobby->id);
    OnTurnStarted(active_lobby);
    BroadcastMatchState(active_lobby);
    ScheduleWindowTick(active_lobby);
}

/**
 * @brief Handles a host-only Creative control command after authorization.
 */
void MatchController::HandleDirectorCommand(WsContext context, const json& message) {
    // INFO: the Director flushes its events before OnTurnStarted. A prompt it
    //       creates therefore sees an empty draw batch and gets no grace;
    //       creative-mode scripts do not draw through a human prompt.
    Lobby* active_lobby = lobby_store_.GetLobbyById(context.socket_data->lobby_id);
    if (!active_lobby) {
        return;
    }

    std::string request_identifier = ws::GetOr<std::string>(message, "request_id", "");

    LobbyMember* member = active_lobby->FindMember(context.socket_data->username);
    if (member && member->is_spectator) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kSpectatorCannotAct, request_identifier);
        return;
    }

    if (!active_lobby->session) {
        return;
    }

    if (context.socket_data->username != active_lobby->host) {
        Logger::Warn("director command dropped: sender is not host");
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kNotHost, request_identifier);
        return;
    }
    if (!active_lobby->settings.creative) {
        Logger::Warn("director command dropped: lobby is not Creative");
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidPayload, request_identifier,
                               "lobby is not Creative");
        return;
    }
    if (active_lobby->settings.ranked) {
        Logger::Warn("director command dropped: ranked lobbies reject director control");
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidPayload, request_identifier,
                               "ranked lobbies reject director control");
        return;
    }

    std::string op = ws::GetOr<std::string>(message, "op", "");
    if (!match::ops::MakeDefaultRuntime().IsDirectorOp(op)) {
        Logger::Warn("director command dropped: operation is not whitelisted");
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidPayload, request_identifier,
                               "operation is not whitelisted");
        return;
    }

    if (op == "xray") {
        const json args = message.value("args", json::object());
        // INFO: `args` is untrusted wire input: value() on a non-object
        //       throws (type_error.306) and would surface as a generic
        //       "Malformed request" through the router catch. Reject it here
        //       with a specific error instead.
        if (!args.is_object()) {
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "args must be an object");
            return;
        }
        if (!args.contains("enabled") || !args["enabled"].is_boolean()) {
            Logger::Warn("director command dropped: xray needs a boolean enabled");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "xray needs a boolean enabled");
            return;
        }
        const bool enabled = args["enabled"].get<bool>();
        // INFO: xray only controls the host's card projection. Director
        //       control stays available when xray is off: the host keeps
        //       every other whitelisted op either way.
        active_lobby->session->SetDirector(active_lobby->host, enabled);
        Logger::Info("[Director] xray toggled: ", enabled ? "on" : "off");
        BroadcastMatchState(active_lobby);
        return;
    }
    if (op == "pause") {
        const uint32_t lobby_id = active_lobby->id;
        const bool paused = paused_lobbies_.insert(lobby_id).second;
        if (paused) {
            paused_lobby_ids_by_code_[active_lobby->invite_code] = lobby_id;
        } else {
            paused_lobbies_.erase(lobby_id);
            paused_lobby_ids_by_code_.erase(active_lobby->invite_code);
        }
        Logger::Info("[Director] pause toggled: ", paused ? "on" : "off");
        ClearCreativeTimers(lobby_id);
        if (!paused) {
            // INFO: resume exactly like a turn start: the loading barrier may
            //       still be closed, so re-arm its timeout as well.
            ArmReadyTimer(active_lobby);
            OnTurnStarted(active_lobby);
        }
        BroadcastMatchState(active_lobby);
        return;
    }
    if (op == "step") {
        const uint32_t lobby_id = active_lobby->id;
        const bool was_paused = IsLobbyPaused(lobby_id);
        paused_lobbies_.erase(lobby_id);
        ClearCreativeTimers(lobby_id);
        OnTurnStarted(active_lobby);
        if (was_paused) paused_lobbies_.insert(lobby_id);
        return;
    }
    if (op == "force_turn") {
        const uint32_t lobby_id = active_lobby->id;
        ClearLobbyPause(active_lobby);
        ClearCreativeTimers(lobby_id);
        ClearPendingSeatAction(active_lobby);
        active_lobby->session->EmitEvents(broadcaster_);
        OnTurnStarted(active_lobby);
        BroadcastMatchState(active_lobby);
        ScheduleWindowTick(active_lobby);
        return;
    }
    if (op == "script") {
        const json args = message.value("args", json::object());
        // INFO: `args` is untrusted wire input: value() on a non-object
        //       throws (type_error.306) and would surface as a generic
        //       "Malformed request" through the router catch. Reject it here
        //       with a specific error instead.
        if (!args.is_object()) {
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "args must be an object");
            return;
        }
        const std::string seat = ws::GetOr<std::string>(args, "seat", "");
        const LobbyMember* member = active_lobby->FindMember(seat);
        if (member == nullptr || !member->is_bot) {
            Logger::Warn("director command dropped: scripts run on bot seats only");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "scripts run on bot seats only");
            return;
        }
        if (!args.contains("intents") || !args["intents"].is_array()) {
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "script needs an intents array");
            return;
        }
        for (const match::server::BotIntent& intent :
             match::server::ParseBotIntents(args.value("intents", json::array()))) {
            (*script_queues_)[seat].push_back(intent);
        }
        Logger::Info("[Director] script queued for seat: ", seat);
        BroadcastMatchState(active_lobby);
        return;
    }
    if (op == "stack") {
        const json args = message.value("args", json::object());
        // INFO: same non-object `args` guard as the script op above.
        if (!args.is_object()) {
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "args must be an object");
            return;
        }
        std::vector<std::string> kinds;
        if (args.contains("kinds") && args["kinds"].is_array()) {
            for (const json& kind : args["kinds"]) {
                if (kind.is_string()) kinds.push_back(kind.get<std::string>());
            }
        }
        if (!active_lobby->session->StackDrawPile(kinds)) {
            Logger::Warn("director command dropped: unknown stack kind");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "unknown stack kind");
            return;
        }
        Logger::Info("[Director] draw pile stacked");
        BroadcastMatchState(active_lobby);
        return;
    }
    if (op == "checkpoint") {
        if (!match::modload::IsDevContentAllowed()) {
            Logger::Warn("director command dropped: checkpoints are dev-only");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "checkpoints are dev-only");
            return;
        }
        const json args = message.value("args", json::object());
        // INFO: same non-object `args` guard as the script op above.
        if (!args.is_object()) {
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "args must be an object");
            return;
        }
        const std::string mode = ws::GetOr<std::string>(args, "mode", "");
        if (mode == "save") {
            active_lobby->session->StoreCheckpoint(
                active_lobby->session->SaveCheckpoint());
            Logger::Info("[Director] checkpoint saved");
            BroadcastMatchState(active_lobby);
            return;
        }
        if (mode == "load") {
            if (!active_lobby->session->HasCheckpoint()) {
                broadcaster_.SendError(context.socket, context.op_code,
                                       contract::ErrorCode::kInvalidPayload, request_identifier,
                                       "no checkpoint stored");
                return;
            }
            std::map<std::string, nlohmann::json> intents;
            if (!active_lobby->session->RestoreCheckpoint(
                    active_lobby->session->Checkpoint(), &intents)) {
                broadcaster_.SendError(context.socket, context.op_code,
                                       contract::ErrorCode::kInvalidPayload, request_identifier,
                                       "checkpoint restore failed");
                return;
            }
            Logger::Info("[Director] checkpoint restored");
            ClearCreativeTimers(active_lobby->id);
            OnTurnStarted(active_lobby);
            return;
        }
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidPayload, request_identifier,
                               "checkpoint needs mode save or load");
        return;
    }
    if (op == "load_scene") {
        if (!match::modload::IsDevContentAllowed()) {
            Logger::Warn("director command dropped: scenes are dev-only");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "scenes are dev-only");
            return;
        }
        const json args = message.value("args", json::object());
        // INFO: same non-object `args` guard as the script op above.
        if (!args.is_object()) {
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "args must be an object");
            return;
        }
        const std::string name = ws::GetOr<std::string>(args, "name", "");
        if (!match::server::MatchSession::IsValidSceneName(name)) {
            Logger::Warn("director command dropped: invalid scene name");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "invalid scene name");
            return;
        }
        const std::string scenes_dir = Env::Get("UNI_SCENES_DIR", "scenes");
        std::ifstream scene_file(scenes_dir + "/" + name + ".json");
        nlohmann::json scene = nlohmann::json::object();
        bool scene_ok = scene_file.good();
        if (scene_ok) {
            try {
                scene_file >> scene;
            } catch (const nlohmann::json::exception&) {
                scene_ok = false;
            }
        }
        std::map<std::string, nlohmann::json> intents;
        if (!scene_ok ||
            !active_lobby->session->ApplyScene(scene, &intents)) {
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "unknown scene");
            return;
        }
        active_lobby->session->SetSceneIntents(std::move(intents));
        Logger::Info("[Director] scene loaded: ", name);
        ClearCreativeTimers(active_lobby->id);
        OnTurnStarted(active_lobby);
        return;
    }
    if (op == "rename") {
        if (!match::modload::IsDevContentAllowed()) {
            Logger::Warn("director command dropped: rename is dev-only");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "rename is dev-only");
            return;
        }
        const json args = message.value("args", json::object());
        // INFO: same non-object `args` guard as the script op above.
        if (!args.is_object()) {
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "args must be an object");
            return;
        }
        const std::string seat = ws::GetOr<std::string>(args, "seat", "");
        const std::string to = ws::GetOr<std::string>(args, "to", "");
        if (seat.empty() || to.empty()) {
            Logger::Warn("director command dropped: rename needs seat and to names");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "rename needs seat and to names");
            return;
        }
        if (to.size() > static_cast<std::size_t>(contract::kUsernameMax)) {
            Logger::Warn("director command dropped: rename name is too long");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "name is too long");
            return;
        }
        const LobbyMember* seat_member = active_lobby->FindMember(seat);
        if (seat_member == nullptr || seat_member->is_spectator
            || !active_lobby->session->Engine().FindPlayer(seat).has_value()) {
            Logger::Warn("director command dropped: unknown rename seat");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "unknown seat");
            return;
        }
        if (active_lobby->FindMember(to) != nullptr
            || active_lobby->session->Engine().FindPlayer(to).has_value()) {
            Logger::Warn("director command dropped: rename name is already taken");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "name is already taken");
            return;
        }
        if (!active_lobby->session->RenameSeat(seat, to)) {
            Logger::Warn("director command dropped: rename failed");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "rename failed");
            return;
        }
        // INFO: the engine seat moved; the lobby roster (username key, host,
        //       spectator POV targets) follows the same rename.
        if (LobbyMember* renamed = active_lobby->FindMember(seat)) {
            renamed->username = to;
        }
        if (active_lobby->host == seat) active_lobby->host = to;
        for (LobbyMember& viewer : active_lobby->members) {
            if (viewer.viewed_username == seat) viewer.viewed_username = to;
        }
        // INFO: a scripted queue is keyed by seat name; drop both the old and
        //       the new key so a rename cannot resurrect a stale script.
        script_queues_->erase(seat);
        script_queues_->erase(to);
        Logger::Info("[Director] seat renamed: ", seat, " -> ", to);
        BroadcastMatchState(active_lobby);
        return;
    }
    if (op == "skin") {
        if (!match::modload::IsDevContentAllowed()) {
            Logger::Warn("director command dropped: skins are dev-only");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "skins are dev-only");
            return;
        }
        const json args = message.value("args", json::object());
        // INFO: same non-object `args` guard as the script op above.
        if (!args.is_object()) {
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "args must be an object");
            return;
        }
        const std::string seat = ws::GetOr<std::string>(args, "seat", "");
        const std::string skin = ws::GetOr<std::string>(args, "skin", "");
        if (seat.empty() || skin.empty()) {
            Logger::Warn("director command dropped: skin needs a seat and a skin");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "skin needs a seat and a skin");
            return;
        }
        const LobbyMember* seat_member = active_lobby->FindMember(seat);
        if (seat_member == nullptr || seat_member->is_spectator
            || !active_lobby->session->Engine().FindPlayer(seat).has_value()) {
            Logger::Warn("director command dropped: unknown skin seat");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "unknown seat");
            return;
        }
        if (!match::server::MatchSession::IsValidSkinValue(skin)) {
            Logger::Warn("director command dropped: unknown skin value");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "unknown skin");
            return;
        }
        if (!active_lobby->session->SetSeatSkin(seat, skin)) {
            Logger::Warn("director command dropped: skin failed");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "skin failed");
            return;
        }
        Logger::Info("[Director] seat skin set: ", seat, " -> ", skin);
        BroadcastMatchState(active_lobby);
        return;
    }
    if (op == "flip") {
        const json args = message.value("args", json::object());
        // INFO: same non-object `args` guard as the script op above. Flip
        //       works in prod: it only reflags an existing seat.
        if (!args.is_object()) {
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "args must be an object");
            return;
        }
        const std::string seat = ws::GetOr<std::string>(args, "seat", "");
        const std::string to = ws::GetOr<std::string>(args, "to", "");
        const bool to_bot = (to == "bot");
        const bool to_human = (to == "human" || to == "player");
        if (seat.empty() || (!to_bot && !to_human)) {
            Logger::Warn("director command dropped: flip needs a seat and to bot or human");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "flip needs a seat and to bot or human");
            return;
        }
        LobbyMember* seat_member = active_lobby->FindMember(seat);
        if (seat_member == nullptr || seat_member->is_spectator
            || !active_lobby->session->Engine().FindPlayer(seat).has_value()) {
            Logger::Warn("director command dropped: unknown flip seat");
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "unknown seat");
            return;
        }
        if (to_bot) {
            if (!active_lobby->session->HandSeatToBot(seat, seat)) {
                Logger::Warn("director command dropped: flip to bot failed");
                broadcaster_.SendError(context.socket, context.op_code,
                                       contract::ErrorCode::kInvalidPayload, request_identifier,
                                       "flip to bot failed");
                return;
            }
            seat_member->is_bot = true;
            seat_member->is_connected = false;
            seat_member->socket = nullptr;
        } else {
            if (!active_lobby->session->RebindPlayer(seat, seat, nullptr)) {
                Logger::Warn("director command dropped: flip to human failed");
                broadcaster_.SendError(context.socket, context.op_code,
                                       contract::ErrorCode::kInvalidPayload, request_identifier,
                                       "flip to human failed");
                return;
            }
            seat_member->is_bot = false;
        }
        Logger::Info("[Director] seat flipped: ", seat, " -> ", to);
        BroadcastMatchState(active_lobby);
        return;
    }
    // INFO: the whitelisted card-control ops act on the live store through the
    //       session. Each validates before mutating, so a rejected command
    //       sends `invalid_payload` and leaves the match unchanged.
    if (op == "materialize_card" || op == "move_card"
        || op == "transfer_card" || op == "remove_card"
        || op == "replace_card" || op == "swap_hands") {
        const json args = message.value("args", json::object());
        // INFO: same non-object `args` guard as the script op above.
        if (!args.is_object()) {
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload, request_identifier,
                                   "args must be an object");
            return;
        }
        const auto parse_card = [](const json& body) -> std::optional<uint32_t> {
            const auto card = body.find("card");
            if (card == body.end() || !card->is_number_integer()) {
                return std::nullopt;
            }
            const int64_t raw = card->get<int64_t>();
            if (raw < 0 || raw > 0xFFFFFFFFLL) return std::nullopt;
            return static_cast<uint32_t>(raw);
        };
        const auto finish = [&](const std::string& log) {
            Logger::Info("[Director] ", log);
            active_lobby->session->EmitEvents(broadcaster_);
            ClearTurnTimer(active_lobby->id);
            OnTurnStarted(active_lobby);
            BroadcastMatchState(active_lobby);
        };
        const auto reject = [&](const std::string& reason) {
            Logger::Warn("director command dropped: ", reason);
            broadcaster_.SendError(context.socket, context.op_code,
                                   contract::ErrorCode::kInvalidPayload,
                                   request_identifier, reason);
        };

        if (op == "swap_hands") {
            const std::string a = ws::GetOr<std::string>(args, "a", "");
            const std::string b = ws::GetOr<std::string>(args, "b", "");
            if (a.empty() || b.empty()) {
                reject("swap_hands needs two seats");
                return;
            }
            if (!active_lobby->session->SwapHands(a, b)) {
                reject("unknown seat or hand");
                return;
            }
            finish("hands swapped: " + a + " <-> " + b);
            return;
        }

        const std::string seat = ws::GetOr<std::string>(args, "seat", "");

        if (op == "materialize_card") {
            const std::string kind = ws::GetOr<std::string>(args, "kind", "");
            if (seat.empty() || kind.empty()) {
                reject("materialize_card needs a seat and a kind");
                return;
            }
            if (!active_lobby->session->MaterializeCard(seat, kind)) {
                reject("unknown seat or kind");
                return;
            }
            finish("card materialized for seat: " + seat);
            return;
        }

        const std::optional<uint32_t> card = parse_card(args);
        if (!card.has_value()) {
            reject("card must be a packed card id");
            return;
        }

        if (op == "remove_card") {
            if (!active_lobby->session->RemoveCard(*card)) {
                reject("unknown card");
                return;
            }
            finish("card removed");
            return;
        }

        if (op == "replace_card") {
            const std::string kind = ws::GetOr<std::string>(args, "kind", "");
            if (kind.empty()) {
                reject("replace_card needs a kind");
                return;
            }
            if (!active_lobby->session->ReplaceCard(*card, kind)) {
                reject("unknown card or kind");
                return;
            }
            finish("card replaced: " + kind);
            return;
        }

        if (seat.empty()) {
            reject(op + " needs a seat");
            return;
        }

        if (op == "move_card") {
            if (!active_lobby->session->MoveCard(*card, seat)) {
                reject("unknown card or seat");
                return;
            }
            finish("card moved to seat: " + seat);
            return;
        }

        if (!active_lobby->session->TransferCard(*card, seat)) {
            reject("unknown card or seat");
            return;
        }
        finish("card transferred to seat: " + seat);
        return;
    }

    // INFO: P1 whitelist allows only the declared op names. Full op
    //       execution through OpRuntime requires a session-level store
    //       context and lands in a later pass. For now the command is
    //       authorized, logged and state is re-broadcast to all clients.
    Logger::Info("[Director] command accepted: ", op);
    active_lobby->session->EmitEvents(broadcaster_);
    ClearTurnTimer(active_lobby->id);
    OnTurnStarted(active_lobby);
    BroadcastMatchState(active_lobby);
}

void MatchController::ClearCreativeTimers(uint32_t lobby_id) {
    timer_service_.Cancel("turn_" + std::to_string(lobby_id));
    timer_service_.Cancel("window_" + std::to_string(lobby_id));
    timer_service_.Cancel("ready_" + std::to_string(lobby_id));
}

bool MatchController::IsLobbyPaused(uint32_t lobby_id) const {
    return paused_lobbies_.contains(lobby_id);
}

void MatchController::ClearLobbyPause(Lobby* lobby) {
    if (lobby == nullptr) return;
    paused_lobbies_.erase(lobby->id);
    paused_lobby_ids_by_code_.erase(lobby->invite_code);
}

void MatchController::ArmReadyTimer(Lobby* lobby) {
    if (lobby == nullptr || !lobby->session) return;
    const uint32_t lobby_id = lobby->id;
    timer_service_.Schedule(
        "ready_" + std::to_string(lobby_id), kReadyBarrierTimeoutMs, false,
        [this, lobby_id]() {
            // INFO: a late timer may not act after the director paused the
            //       lobby (or after a new match re-used the id).
            if (IsLobbyPaused(lobby_id)) return;
            Lobby* current = lobby_store_.GetLobbyById(lobby_id);
            if (current != nullptr) OpenReadyBarrier(current);
        });
}

void MatchController::ClearPendingSeatAction(Lobby* lobby) {
    if (lobby == nullptr || !lobby->session) return;
    lobby->session->ForceTurn();
}

/**
 * @brief Signals the running match instance engine to allocate a fresh card to the requesting user.

/**
 * @brief Signals the running match instance engine to allocate a fresh card to the requesting user.
 * @param context Signaling packet metadata tracking incoming user sockets.
 * @param message JSON input structure containing callback identifiers.
 */
void MatchController::HandleDrawCard(WsContext context, const json& message) {
    Lobby* active_lobby = lobby_store_.GetLobbyById(context.socket_data->lobby_id);
    if (!active_lobby) {
        return;
    }

    std::string request_identifier = ws::GetOr<std::string>(message, "request_id", "");

    LobbyMember* member = active_lobby->FindMember(context.socket_data->username);
    if (member && member->is_spectator) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kSpectatorCannotAct, request_identifier);
        return;
    }

    // INFO: new-engine path.
    if (!active_lobby->session) {
        return;
    }

    if (!active_lobby->session->ReadyBarrierOpen()) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kCannotDraw,
                               request_identifier);
        return;
    }

    if (!active_lobby->session->DrawCard(context.socket_data->username)) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kCannotDraw,
                               request_identifier);
        return;
    }

    active_lobby->session->EmitEvents(broadcaster_);
    // INFO: arm the incoming turn before the snapshot so `turn_deadline_ms`
    //       carries the fresh value (the advance emits it unarmed as 0).
    ClearTurnTimer(active_lobby->id);
    OnTurnStarted(active_lobby);
    BroadcastMatchState(active_lobby);
    ScheduleWindowTick(active_lobby);
}

/**
 * @brief Resolves the owner's decision to keep a playable voluntary draw.
 *
 * Mirrors `HandleDrawCard`'s spectator and ready-barrier guards, then forwards
 * to the session so the parked play/keep choice clears and the turn advances.
 * @param context Signaling packet metadata tracking incoming user sockets.
 * @param message JSON input structure containing callback identifiers.
 */
void MatchController::HandleKeepDrawn(WsContext context, const json& message) {
    Lobby* active_lobby = lobby_store_.GetLobbyById(context.socket_data->lobby_id);
    if (!active_lobby) {
        return;
    }

    std::string request_identifier = ws::GetOr<std::string>(message, "request_id", "");

    LobbyMember* member = active_lobby->FindMember(context.socket_data->username);
    if (member && member->is_spectator) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kSpectatorCannotAct, request_identifier);
        return;
    }

    // INFO: new-engine path.
    if (!active_lobby->session) {
        return;
    }

    if (!active_lobby->session->ReadyBarrierOpen()) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kCannotDraw,
                               request_identifier);
        return;
    }

    if (!active_lobby->session->KeepDrawn(context.socket_data->username)) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidMove,
                               request_identifier);
        return;
    }

    active_lobby->session->EmitEvents(broadcaster_);
    // INFO: arm the incoming turn before the snapshot so `turn_deadline_ms`
    //       carries the fresh value (the advance emits it unarmed as 0).
    ClearTurnTimer(active_lobby->id);
    OnTurnStarted(active_lobby);
    BroadcastMatchState(active_lobby);
    ScheduleWindowTick(active_lobby);
}

/**
 * @brief Forwards localized resolution responses (like color selections) down into pending effect queues.
 * @param context Signaling packet metadata tracking incoming user sockets.
 * @param message Input document carrying state selections.
 */
void MatchController::HandleProvideInput(WsContext context, const json& message) {
    Lobby* active_lobby = lobby_store_.GetLobbyById(context.socket_data->lobby_id);
    if (!active_lobby) return;

    std::string request_identifier = ws::GetOr<std::string>(message, "request_id", "");

    LobbyMember* member = active_lobby->FindMember(context.socket_data->username);
    if (member && member->is_spectator) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kSpectatorCannotAct, request_identifier);
        return;
    }

    // INFO: new-engine path. The prompt channel carries
    //       `{prompt_id, value}` and the value is read RAW: the generated
    //       MatchPromptResponsePayload::Value drops the JSON body.
    if (!active_lobby->session) return;

    if (!active_lobby->session->ReadyBarrierOpen()) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kCannotDraw,
                               request_identifier);
        return;
    }

    auto prompt_id = ws::Get<std::string>(message, "prompt_id");
    const auto value_it = message.find("value");
    if (!prompt_id || value_it == message.end()) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidPayload,
                               request_identifier);
        return;
    }

    if (!active_lobby->session->SubmitInput(context.socket_data->username,
                                            *prompt_id, *value_it)) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidMove,
                               request_identifier);
        return;
    }

    active_lobby->session->EmitEvents(broadcaster_);
    // INFO: arm the incoming turn before the snapshot so `turn_deadline_ms`
    //       carries the fresh value (the advance emits it unarmed as 0).
    ClearTurnTimer(active_lobby->id);
    OnTurnStarted(active_lobby);
    BroadcastMatchState(active_lobby);
    ScheduleWindowTick(active_lobby);
}

/**
 * @brief Routes an open response-window reply to the session.
 *
 * `pass: true` declines the window; otherwise `card_id` (CompactCardV2.bits)
 * plays a response card. A message carrying neither is an invalid payload.
 * @param context Signaling packet metadata tracking incoming user sockets.
 * @param message Input document carrying `pass` and/or `card_id`.
 */
void MatchController::HandleWindowResponse(WsContext context, const json& message) {
    Lobby* active_lobby = lobby_store_.GetLobbyById(context.socket_data->lobby_id);
    if (!active_lobby) return;

    std::string request_identifier = ws::GetOr<std::string>(message, "request_id", "");

    LobbyMember* member = active_lobby->FindMember(context.socket_data->username);
    if (member && member->is_spectator) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kSpectatorCannotAct, request_identifier);
        return;
    }

    if (!active_lobby->session) return;

    if (!active_lobby->session->ReadyBarrierOpen()) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kCannotDraw,
                               request_identifier);
        return;
    }

    auto payload_res = ws::ParsePayload<ws::MatchWindowResponsePayload>(message);
    if (!payload_res) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidPayload,
                               request_identifier,
                               payload_res.error().message);
        return;
    }

    const std::string& username = context.socket_data->username;
    bool accepted = false;
    if (payload_res->pass.value_or(false)) {
        accepted = active_lobby->session->PassWindow(username);
    } else if (payload_res->card_id.has_value()) {
        accepted = active_lobby->session->RespondWindow(
            username, static_cast<uint32_t>(*payload_res->card_id));
    } else {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidPayload,
                               request_identifier);
        return;
    }

    if (!accepted) {
        broadcaster_.SendError(context.socket, context.op_code,
                               contract::ErrorCode::kInvalidMove,
                               request_identifier);
        return;
    }

    active_lobby->session->EmitEvents(broadcaster_);
    // INFO: arm the incoming turn before the snapshot so `turn_deadline_ms`
    //       carries the fresh value (the advance emits it unarmed as 0).
    ClearTurnTimer(active_lobby->id);
    OnTurnStarted(active_lobby);
    BroadcastMatchState(active_lobby);
    ScheduleWindowTick(active_lobby);
}

/**
 * @brief Records which player a spectator is watching, for the per-player
 * spectator counts in the match state.
 * @param context Caller's socket/session context.
 * @param message Incoming spectator_view payload.
 */
void MatchController::HandleSpectatorView(WsContext context, const json& message) {
    Lobby* active_lobby = lobby_store_.GetLobbyById(context.socket_data->lobby_id);
    if (!active_lobby || !active_lobby->session) return;

    LobbyMember* member = active_lobby->FindMember(context.socket_data->username);
    // Only spectators have a viewed player; a seated player's own POV is
    // implicit and must not be overwritten by a stray message.
    if (!member || !member->is_spectator) return;

    auto payload_res = ws::ParsePayload<ws::SpectatorViewPayload>(message);
    if (!payload_res) return;

    std::string viewed = payload_res->viewed_username.value_or("");
    // Ignore a target that isn't actually in this match, so a stale or
    // malicious username can't create a phantom count or hide the spectator
    // from every real seat.
    if (!viewed.empty() && !active_lobby->session->Engine().FindPlayer(viewed)) {
        viewed.clear();
    }

    member->viewed_username = viewed;
    BroadcastMatchState(active_lobby);
}

/**
 * @brief Builds the snapshot inputs that the lobby owns (spectator counts).
 * @param current_lobby Lobby whose members are counted.
 * @return Snapshot options for `MatchSession`.
 */
match::view::SnapshotOptions MatchController::BuildSnapshotOptions(
    Lobby* current_lobby) {
    // Per-player spectator counts: each viewer sees how many people are
    // watching a given player's POV, not the whole lobby's spectator total. A
    // spectator with no explicit POV choice is attributed to whoever's turn it
    // is, matching the client's default "follow the current turn" view.
    match::view::SnapshotOptions options;
    const std::string current_turn =
        current_lobby->session->Engine().GetCurrentPlayerUsername();
    for (const auto& member : current_lobby->members) {
        if (!member.is_spectator || !member.is_connected) continue;
        options.spectator_count++;
        const std::string target =
            member.viewed_username.empty() ? current_turn : member.viewed_username;
        options.spectator_counts[target]++;
    }
    // INFO: the session owns the Creative skin overrides; the lobby just
    //       carries them into the snapshot it builds.
    options.skin_overrides = current_lobby->session->SkinOverrides();
    return options;
}

/**
 * @brief Broadcasts each connected recipient their filtered match snapshot.
 * @param current_lobby Target room pointer whose context needs to be synchronized.
 */
void MatchController::BroadcastMatchState(Lobby* current_lobby) {
    if (!current_lobby || !current_lobby->session) return;

    // INFO: settle the payout BEFORE the snapshot broadcast: it ends with the
    //       one-shot match_over frame, which carries the payouts.
    const bool match_over = current_lobby->session->Engine().IsMatchOver();
    if (match_over) {
        // INFO: a finished match owns no pause or scripted bot queue; drop both
        //       before teardown so a rematch in the same lobby starts clean.
        ClearLobbyPause(current_lobby);
        script_queues_->clear();
        lobby_store_.SettleMatchPayout(current_lobby->id);
    }
    // INFO: the flag is tested before Global() is touched, so an off server
    //       pays one branch here. The recorded bytes are the accepted
    //       `match_state_updated` frames only: uncompressed, drops excluded,
    //       no `defs` or `match_over` bytes.
    TickMetrics* metrics = TickMetrics::MaybeGlobal();
    const std::uint64_t snapshot_bytes =
        current_lobby->session->BroadcastSnapshot(
            broadcaster_, BuildSnapshotOptions(current_lobby));
    if (metrics != nullptr) {
        metrics->RecordBroadcast(snapshot_bytes);
    }
    if (match_over) lobby_store_.NotifyMatchOver(current_lobby->id);
}

/**
 * @brief Sets turn constraints, routing automatic simulation threads on bot turns or player timeouts.
 * @param active_lobby Target active match room layout evaluated.
 */
void MatchController::OnTurnStarted(Lobby* active_lobby) {
    if (!active_lobby || !active_lobby->session) return;
    OnTurnStartedSession(active_lobby);
}

/**
 * @brief Handles a seat's `match_client_ready` report and advances the barrier.
 * @param context Signaling packet metadata tracking incoming user sockets.
 * @param message JSON input structure (unused).
 */
void MatchController::HandleClientReady(WsContext context, const json&) {
    Lobby* active_lobby = lobby_store_.GetLobbyById(context.socket_data->lobby_id);
    if (active_lobby == nullptr || !active_lobby->session) return;
    active_lobby->session->MarkSeatReady(context.socket_data->username, broadcaster_);
    TryOpenReadyBarrier(active_lobby);
}

/**
 * @brief Answers a recipient's `match_snapshot_request` (rate limited).
 * @param context Context of the calling socket.
 * @param message JSON payload (unused).
 */
void MatchController::HandleSnapshotRequest(WsContext context, const json&) {
    Lobby* active_lobby = lobby_store_.GetLobbyById(context.socket_data->lobby_id);
    if (active_lobby == nullptr || !active_lobby->session) return;
    active_lobby->session->HandleSnapshotRequest(
        broadcaster_, context.socket_data->username,
        BuildSnapshotOptions(active_lobby));
}

/**
 * @brief Opens the ready barrier when every pending seat has reported loaded.
 * @param lobby Target lobby whose session owns the barrier.
 */
void MatchController::TryOpenReadyBarrier(Lobby* lobby) {
    if (lobby == nullptr || !lobby->session) return;
    if (!lobby->session->ReadyBarrierComplete()) return;
    OpenReadyBarrier(lobby);
}

/**
 * @brief Opens the ready barrier unconditionally and arms the first turn.
 * @param lobby Target lobby whose session owns the barrier.
 */
void MatchController::OpenReadyBarrier(Lobby* lobby) {
    if (lobby == nullptr || !lobby->session) return;
    timer_service_.Cancel("ready_" + std::to_string(lobby->id));
    if (!lobby->session->OpenReadyBarrier(broadcaster_)) return;
    OnTurnStarted(lobby);
    BroadcastMatchState(lobby);
}

bool MatchController::ResolveAfkHeldDraw(
    match::server::MatchSession& session, const std::string& username) {
    const std::optional<match::engine::PendingPlayDrawn>& hold =
        session.Engine().PendingPlayDrawnState();
    if (!hold.has_value()) return false;
    const auto player = session.Engine().FindPlayer(username);
    if (!player.has_value() || !(hold->player == *player)) return false;
    return session.KeepDrawn(username);
}

/**
 * @brief New-engine turn driver.
 *
 * Replaces the legacy timeout policy with the seam: any bot or
 * disconnected seat that must act is driven one `BotStep` at a time behind a
 * short bot-thinking timer, while a connected human keeps the full
 * turn-time-limit timer for AFK takeover and prompt timeouts. One action per
 * timer fire keeps every step individually observable (broadcast between
 * steps) and bounded (each accepted step makes progress).
 * @param active_lobby Target active match room whose session must advance.
 */
void MatchController::OnTurnStartedSession(Lobby* active_lobby) {
    match::server::MatchSession& session = *active_lobby->session;
    // INFO: A finished engine must still notify the lobby store
    //       so `lobby.session` / `match_id` are torn down (else a rematch is
    //       rejected with `kMatchAlreadyStarted`); BroadcastMatchState is
    //       idempotent and owns the terminal `match_over` send.
    if (session.Engine().IsMatchOver()) {
        BroadcastMatchState(active_lobby);
        return;
    }
    if (IsLobbyPaused(active_lobby->id)) {
        // INFO: director pause freezes the turn driver; no clock sync,
        //       no bot scheduling, no timer arming while paused.
        BroadcastMatchState(active_lobby);
        return;
    }
    for (const auto& [seat, intents] : session.TakeSceneIntents()) {
        const LobbyMember* member = active_lobby->FindMember(seat);
        if (member == nullptr || !member->is_bot) {
            Logger::Warn("scene intent dropped: scripts run on bot seats only");
            continue;
        }
        for (const match::server::BotIntent& intent :
             match::server::ParseBotIntents(intents)) {
            (*script_queues_)[seat].push_back(intent);
        }
    }

    // INFO: the loading barrier gates the first turn clock; opening it calls
    //       back into this driver.
    if (!session.ReadyBarrierOpen()) return;

    // INFO: The turn clock is armed once per turn and paused while a
    //       prompt or window is pending; each prompt runs its own clock. The
    //       AFK/bot policy stays the controller's single-shot `turn_` timer;
    //       the engine deadlines are display/reconnect truth.
    const int64_t time_limit_ms = active_lobby->settings.turn_time_limit_ms;
    session.Engine().SyncClocks(time_limit_ms);

    const std::vector<std::string> actors = PendingActors(session);
    std::vector<std::string> auto_actors;
    std::string human_actor;
    for (const std::string& actor : actors) {
        if (IsAutoActor(*active_lobby, actor)) {
            auto_actors.push_back(actor);
            continue;
        }
        if (human_actor.empty()) human_actor = actor;
    }
    const std::string auto_actor =
        auto_actors.empty() ? std::string() : auto_actors.front();

    const uint32_t lobby_id = active_lobby->id;

    if (!auto_actor.empty()) {
        const LobbyMember* actor_member = active_lobby->FindMember(auto_actor);
        const bool disconnected_human =
            actor_member != nullptr && !actor_member->is_bot;
        int delay_ms;
        if (session.Engine().WindowHoldMs() > 0) {
            delay_ms = std::uniform_int_distribution<int>(
                kBotHoldReactionMinMs, kBotHoldReactionMaxMs - 1)(rng_);
        } else if (disconnected_human ||
                   active_lobby->settings.bot_mode ==
                       BotTakeoverMode::kPlayInstantly) {
            delay_ms = bot_instant_delay_ms_;
        } else {
            delay_ms = std::uniform_int_distribution<int>(
                bot_wait_min_ms_, bot_wait_max_ms_ - 1)(rng_);
        }

        SetTurnTimer(lobby_id, delay_ms, [this, lobby_id, auto_actors]() {
            if (IsLobbyPaused(lobby_id)) return;
            Lobby* verified_lobby = lobby_store_.GetLobbyById(lobby_id);
            if (verified_lobby == nullptr || !verified_lobby->session) return;
            if (verified_lobby->session->Engine().IsMatchOver()) return;
            // INFO: one bot turn in uni_bot_turn_us, not in the client-action
            //       histogram: this fire never passes the router. The span
            //       includes the nested OnTurnStarted arming, which is real
            //       work per bot turn.
            const TickMetrics::TurnScope turn(TickMetrics::MaybeGlobal(), "bot_turn");
            // INFO: a window responder that cannot act yet (a non-victim, or
            //       the victim inside the hold) must not starve the others.
            for (const std::string& actor : auto_actors) {
                match::server::ScriptedBotPolicy policy(
                    script_queues_, BotSeed(lobby_id, actor),
                    verified_lobby->session->PromptSchemas());
                if (match::server::BotStep(*verified_lobby->session, policy,
                                           actor)) {
                    break;
                }
            }
            verified_lobby->session->Tick();
            // INFO: Flush the bot step's engine events before
            //       the snapshot; otherwise an all-bot match emits no
            //       `match_event` until the next human input.
            verified_lobby->session->EmitEvents(broadcaster_);
            OnTurnStarted(verified_lobby);
            BroadcastMatchState(verified_lobby);
        });
        // INFO: bot wakes are sparse, so the window also gets its own tick to
        //       close the group when its line runs out.
        ScheduleWindowTick(active_lobby);
        return;
    }

    if (human_actor.empty()) {
        return;
    }

    // INFO: a connected human gets whatever is left on the clock they are
    //       acting against; if it expires a bot answers for them (AFK
    //       takeover). A window responder is covered by the window tick.
    const int afk_delay_ms =
        static_cast<int>(ActorTimeLeftMs(session, time_limit_ms));
    SetTurnTimer(lobby_id, afk_delay_ms,
                 [this, lobby_id, human_actor]() {
        if (IsLobbyPaused(lobby_id)) return;
        Lobby* verified_lobby = lobby_store_.GetLobbyById(lobby_id);
        if (verified_lobby == nullptr || !verified_lobby->session) return;
        if (verified_lobby->session->Engine().IsMatchOver()) return;
        // INFO: the AFK takeover is a timer turn like a bot turn, so it is
        //       timed in uni_bot_turn_us and its broadcasts belong to
        //       `afk_turn`. The span includes the "Bot playing" log line.
        const TickMetrics::TurnScope turn(TickMetrics::MaybeGlobal(), "afk_turn");
        // INFO: a held playable draw resolves as the engine's auto-keep on
        //       timeout; the takeover bot must not play it (that would invert
        //       the play/keep promise and risk an unintended win).
        if (!ResolveAfkHeldDraw(*verified_lobby->session, human_actor)) {
            Logger::Info("[MATCH] Bot playing for AFK player: ", human_actor);
            match::server::ScriptedBotPolicy policy(
                script_queues_, BotSeed(lobby_id, human_actor),
                verified_lobby->session->PromptSchemas());
            match::server::BotStep(*verified_lobby->session, policy,
                                   human_actor);
        }
        verified_lobby->session->Tick();
        // INFO: Flush the takeover step's engine events before
        //       the snapshot so AFK plays reach the wire as `match_event`.
        verified_lobby->session->EmitEvents(broadcaster_);
        OnTurnStarted(verified_lobby);
        BroadcastMatchState(verified_lobby);
    });
    ScheduleWindowTick(active_lobby);
}

/**
 * @brief Schedules a single-shot turn timer via the ITimerService.
 * @param lobby_id Numeric lobby ID, used as the timer key.
 * @param timeout_ms Milliseconds before the timer fires.
 * @param callback Invoked when the timer expires.
 */
void MatchController::SetTurnTimer(uint32_t lobby_id, int timeout_ms,
                                   std::function<void()> callback) {
    const std::string key = "turn_" + std::to_string(lobby_id);
    timer_service_.Schedule(key, timeout_ms, false, std::move(callback));
}

/**
 * @brief Cancels the turn timer for a given lobby.
 * @param lobby_id ID of the lobby whose timer to cancel.
 */
void MatchController::ClearTurnTimer(uint32_t lobby_id) {
    timer_service_.Cancel("turn_" + std::to_string(lobby_id));
}

/**
 * @brief Arms (or cancels) the response-window timeout tick.
 * @param lobby Target lobby whose open window should be watched.
 */
void MatchController::ScheduleWindowTick(Lobby* lobby) {
    if (lobby == nullptr) return;

    const std::string key = "window_" + std::to_string(lobby->id);
    if (!lobby->session || !lobby->session->Engine().WindowOpen()) {
        timer_service_.Cancel(key);
        return;
    }

    // INFO: the engine window deadline is absolute epoch ms on the engine's own
    //       clock (seam); derive the remaining lifetime from that same clock
    //       so an injected test clock stays consistent.
    match::server::MatchSession& session = *lobby->session;

    const int64_t upper     = std::max<int64_t>(
        100, static_cast<int64_t>(lobby->settings.turn_time_limit_ms));
    const int64_t now       = session.Engine().Timers().Turn().Now();
    const json window = session.Engine().ExportWindow();
    int64_t deadline = window.value("deadline_ms", int64_t{0});
    // INFO: a recorded winner closes a held group at the hold end, so the
    //       tick targets that instant instead of the full duration.
    const int64_t hold_ms = window.value("hold_ms", int64_t{0});
    const bool has_winner = std::any_of(
        window["responses"].begin(), window["responses"].end(),
        [](const json& response) { return !response.value("pass", false); });
    if (hold_ms > 0 && has_winner && deadline > 0) {
        const int64_t hold_end =
            deadline - window.value("duration_ms", int64_t{0}) + hold_ms;
        if (hold_end > now) deadline = hold_end;
        else deadline = now;
    }
    const int64_t remaining =
        std::clamp<int64_t>(deadline > 0 ? deadline - now : 0, 100, upper);

    const uint32_t id = lobby->id;
    timer_service_.Schedule(key, static_cast<int>(remaining), false,
                            [this, id]() {
        if (IsLobbyPaused(id)) return;
        Lobby* current = lobby_store_.GetLobbyById(id);
        if (current == nullptr || !current->session) return;
        if (current->session->Engine().IsMatchOver()) return;
        // INFO: the window tick is the third timer path into the engine. Its
        //       broadcasts go to `window_tick`; the span covers the tick, the
        //       event flush and every re-arm this fire does.
        const TickMetrics::TurnScope turn(TickMetrics::MaybeGlobal(), "window_tick");
        current->session->Tick();
        current->session->EmitEvents(broadcaster_);
        if (current->session->Engine().WindowOpen()) {
            BroadcastMatchState(current);
            ScheduleWindowTick(current);
            return;
        }
        // INFO: the close resolved the window route and may have advanced the
        //       turn; re-arm the turn driver for the new actor so the timer
        //       armed for a window responder cannot fire as a stale AFK
        //       takeover.
        ClearTurnTimer(id);
        OnTurnStarted(current);
        BroadcastMatchState(current);
        ScheduleWindowTick(current);
    });
}
