/**
 * @file chat_controller.cpp
 * @brief Implementation of the ChatController class handling chat messages
 * over WebSocket.
 */

#include <controllers/chat_controller.hpp>
#include <common/ws.hpp>
#include <common/payloads.hpp>
#include <common/env.hpp>
#include <services/auth_service.hpp>
#include <cstdint>
#include <optional>

using json = nlohmann::json;

namespace {
constexpr const char* kGlobalChatTopic = "global";
constexpr size_t kMaxChatMessageChars = 512;

size_t CountUtf8CodePoints(const std::string& text) {
    size_t count = 0;
    for (unsigned char byte : text) {
        if ((byte & 0xC0) != 0x80) ++count;
    }
    return count;
}

/**
 * @brief True when a chat line carries a character that can break the client.
 *
 * Control bytes (NUL, CR/LF, escapes) and the bidi/format code points that
 * reorder or hide the rest of a line are refused. The client escapes HTML, so
 * this is about spoofing and log hygiene, not XSS.
 */
bool HasDisallowedChatChars(const std::string& text) {
    for (std::size_t i = 0; i < text.size();) {
        const auto byte = static_cast<unsigned char>(text[i]);
        if (byte < 0x20 || byte == 0x7F) return true;
        if (byte < 0x80) {
            ++i;
            continue;
        }
        std::uint32_t code = 0;
        std::size_t length = 0;
        if ((byte & 0xE0) == 0xC0) {
            code = byte & 0x1F;
            length = 2;
        } else if ((byte & 0xF0) == 0xE0) {
            code = byte & 0x0F;
            length = 3;
        } else if ((byte & 0xF8) == 0xF0) {
            code = byte & 0x07;
            length = 4;
        } else {
            return true;  // stray continuation byte
        }
        if (i + length > text.size()) return true;
        for (std::size_t k = 1; k < length; ++k) {
            const auto next = static_cast<unsigned char>(text[i + k]);
            if ((next & 0xC0) != 0x80) return true;
            code = (code << 6) | (next & 0x3F);
        }
        const bool format_char =
            (code >= 0x200B && code <= 0x200F) ||  // zero-width, bidi marks
            (code >= 0x202A && code <= 0x202E) ||  // bidi overrides
            (code >= 0x2066 && code <= 0x2069) ||  // bidi isolates
            code == 0xFEFF;                        // BOM
        if (format_char) return true;
        i += length;
    }
    return false;
}

/** Builds a `chat_history` frame from one shard, oldest message first. */
json MakeChatHistoryResponse(const std::string& request_id, const std::string& channel,
                             const std::optional<std::string>& target,
                             const ChatHistoryPage& page) {
    auto resp = ws::MakeResponse(ws::ServerAction::kChatHistory, request_id);
    resp["channel"] = channel;
    if (target.has_value()) resp["target"] = *target;
    resp["has_more"] = page.has_more;
    resp["messages"] = json::array();
    for (const auto& entry : page.messages) {
        resp["messages"].push_back(
            {{"id", entry.id}, {"username", entry.username}, {"message", entry.message}});
    }
    return resp;
}
}  // namespace

ChatController::ChatController(IActionRouter& router, IBroadcaster& broadcast,
                               IPresenceStore& presence, int send_global_history_on_join,
                               int global_history_limit, ILobbyStore* lobby_store)
    : action_router_(router), broadcaster_(broadcast), presence_(presence),
      send_global_history_on_join_(send_global_history_on_join >= 0
                                        ? send_global_history_on_join != 0
                                        : Env::Get("CHAT_GLOBAL_HISTORY_ON_JOIN", "1") != "0"),
      global_history_limit_(global_history_limit != kUnsetHistoryLimit
                                 ? global_history_limit
                                 : Env::GetInt("CHAT_GLOBAL_HISTORY_SIZE", 64)) {
    action_router_.On(ws::ClientAction::kChatSend, [this](WsContext ctx, const json& msg) {
        HandleChatSend(ctx, msg);
        return true;
    });
    action_router_.On(ws::ClientAction::kChatHistoryRequest,
                       [this](WsContext ctx, const json& msg) {
        HandleChatHistoryRequest(ctx, msg);
        return true;
    });

    if (lobby_store != nullptr) {
        lobby_store->OnLobbyDestroyed([this](const std::string& lobby_code) {
            chat_service_.ClearLobbyHistory(lobby_code);
        });
    }
}

void ChatController::OnOpen(AppWebSocket* socket, PerSocketData* socket_data) {
    (void)socket_data;
    broadcaster_.Subscribe(socket, kGlobalChatTopic);

    if (!send_global_history_on_join_) return;

    // global_history_limit_ is env/constructor-resolved (trusted), so a -1
    // override is allowed here to mean "the whole in-memory buffer, one shard".
    auto page = chat_service_.GetGlobalHistoryPage(std::nullopt, global_history_limit_);
    broadcaster_.SendJson(socket, MakeChatHistoryResponse("", "global", std::nullopt, page));
}

void ChatController::HandleChatSend(WsContext ctx, const json& message) {
    const std::string request_id = ws::GetOr<std::string>(message, "request_id", "");

    auto payload_res = ws::ParsePayload<ws::ChatSendPayload>(message);
    if (!payload_res) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                               request_id, payload_res.error().message);
        return;
    }

    const std::string& username = ctx.socket_data->username;

    const size_t message_chars = CountUtf8CodePoints(payload_res->message);
    if (message_chars == 0 || message_chars > kMaxChatMessageChars) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                               request_id, "message must be 1-512 characters");
        return;
    }
    if (HasDisallowedChatChars(payload_res->message)) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                               request_id,
                               "message contains control or direction characters");
        return;
    }

    if (!chat_service_.AllowSend(username)) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kRateLimited,
                               request_id);
        return;
    }
    // INFO: a guest gets a fresh name on every session, so the per-username
    //       bucket is free to reset. Guests share an IP bucket on top of it.
    if (username.starts_with("Guest#") &&
        !chat_service_.AllowSend("ip:" + ctx.socket_data->ip)) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kRateLimited,
                               request_id);
        return;
    }

    if (payload_res->channel == kGlobalChatTopic) {
        chat_service_.PostGlobalMessage(username, payload_res->message);

        auto resp = ws::MakeResponse(ws::ServerAction::kChatMessage, request_id);
        resp["username"] = username;
        resp["message"]  = payload_res->message;
        resp["channel"]  = kGlobalChatTopic;
        broadcaster_.PublishJson(kGlobalChatTopic, resp);
        return;
    }

    if (payload_res->channel == "lobby") {
        if (ctx.socket_data->lobby_code.empty()) {
            broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kNotInLobby,
                                   request_id);
            return;
        }

        chat_service_.PostLobbyMessage(ctx.socket_data->lobby_code, username, payload_res->message);

        auto resp = ws::MakeResponse(ws::ServerAction::kChatMessage, request_id);
        resp["username"] = username;
        resp["message"]  = payload_res->message;
        resp["channel"]  = "lobby";
        broadcaster_.PublishJson("lobby_" + ctx.socket_data->lobby_code, resp);
        return;
    }

    if (payload_res->channel == "dm") {
        // INFO: Guests rotate identity per session, so a DM from a guest is
        //       unsolicited mail from an unaccountable name.
        if (username.starts_with("Guest#")) {
            broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                                   request_id, "Verify your email to send direct messages");
            return;
        }
        if (!payload_res->target.has_value()) {
            broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                                   request_id, "Missing DM target");
            return;
        }

        const std::string recipient = *payload_res->target;
        const bool recipient_known = presence_.GetSocket(recipient) != nullptr ||
                                     chat_service_.UserExists(recipient);
        if (recipient == username || !recipient_known) {
            broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                                   request_id, "Invalid DM target");
            return;
        }
        auto send_result = chat_service_.SendDirectMessage(username, recipient,
                                                            payload_res->message);
        if (!send_result) {
            broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                                   request_id, send_result.error().message);
            return;
        }

        auto resp = ws::MakeResponse(ws::ServerAction::kChatMessage, request_id);
        resp["username"] = username;
        resp["message"]  = payload_res->message;
        resp["channel"]  = "dm";
        resp["target"]   = recipient;

        // INFO: the DM frame is byte-identical for both recipients, so dump
        //       it once and send the shared bytes twice (2 sends, 1 dump).
        const std::string frame = resp.dump();
        broadcaster_.Send(ctx.socket, frame);

        AppWebSocket* recipient_socket = presence_.GetSocket(recipient);
        if (recipient_socket != nullptr) {
            broadcaster_.Send(recipient_socket, frame);
        }
        return;
    }

    broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                           request_id, "Unsupported chat channel");
}

void ChatController::HandleChatHistoryRequest(WsContext ctx, const json& message) {
    const std::string request_id = ws::GetOr<std::string>(message, "request_id", "");

    auto payload_res = ws::ParsePayload<ws::ChatHistoryRequestPayload>(message);
    if (!payload_res) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                               request_id, payload_res.error().message);
        return;
    }

    const std::string& username = ctx.socket_data->username;
    const std::string channel = payload_res->channel.value_or("dm");
    // limit is untrusted client input, GetGlobalHistoryPage/GetDirectHistoryPage
    // both clamp it to [1, kMaxShardSize] (or default when <= 0); a client can
    // never request the unbounded (-1) mode reserved for the OnOpen push.
    const int limit = payload_res->limit.value_or(0);

    if (channel == "global") {
        auto page = chat_service_.GetGlobalHistoryPage(payload_res->before_id, limit);
        broadcaster_.SendJson(ctx.socket,
                              MakeChatHistoryResponse(request_id, "global", std::nullopt, page));
        return;
    }

    if (channel == "lobby") {
        // lobby_code comes from the socket's own membership, never client
        // input, a client can't fish for another lobby's chat history.
        if (ctx.socket_data->lobby_code.empty()) {
            broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kNotInLobby,
                                   request_id);
            return;
        }
        auto page = chat_service_.GetLobbyHistoryPage(ctx.socket_data->lobby_code,
                                                      payload_res->before_id, limit);
        broadcaster_.SendJson(ctx.socket,
                              MakeChatHistoryResponse(request_id, "lobby", std::nullopt, page));
        return;
    }

    if (!payload_res->target.has_value()) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInvalidPayload,
                               request_id, "Missing DM target");
        return;
    }

    auto page_res = chat_service_.GetDirectHistoryPage(username, *payload_res->target,
                                                        payload_res->before_id, limit);
    if (!page_res) {
        broadcaster_.SendError(ctx.socket, ctx.op_code, contract::ErrorCode::kInternalError,
                               request_id, page_res.error().message);
        return;
    }

    broadcaster_.SendJson(
        ctx.socket, MakeChatHistoryResponse(request_id, "dm", *payload_res->target, *page_res));
}
