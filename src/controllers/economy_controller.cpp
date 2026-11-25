#include <controllers/economy_controller.hpp>

#include <common/http.hpp>
#include <services/auth_service.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

/**
 * @file economy_controller.cpp
 * @brief Wire glue for the economy API: resolve the session, then delegate the
 *        rules to `uni::economy::EconomyService`. Every write body is capped
 *        before it reaches the service.
 */

using json = nlohmann::json;

namespace {

/** @brief The documented body limit for a `POST /shop/buy`. */
constexpr std::size_t kMaxBuyBytes = 8 * 1024;
constexpr std::int64_t kMaxExpectedPrice = 1000000000;

/** @brief The same 8 KiB rule for the wishlist and cosmetic writes. */
constexpr std::size_t kMaxWriteBytes = 8 * 1024;

// INFO: Transport cap above the documented body limits so the handler owns the
//       8 KiB rule and answers 400; ReadBody's own cap only stops runaway
//       uploads (413).
constexpr std::size_t kReadBodyCapBytes = 64 * 1024;

/** @brief Guests are the only identities whose name carries a '#'. */
bool IsGuest(const std::string& username) {
    return username.starts_with("Guest#");
}

/** @brief Session token: auth_token first, then ws_token for guests/embeds. */
std::optional<std::string> SessionToken(AppRequest* req) {
    std::string_view cookies = req->getHeader("cookie");
    auto token = http::GetCookieValue(cookies, "auth_token");
    if (!token || token->empty()) {
        token = http::GetCookieValue(cookies, "ws_token");
    }
    if (!token || token->empty()) return std::nullopt;
    return token;
}

/** @brief Write `{ "error": code, "detail": detail }` with `status`. */
void WriteError(AppResponse* res, const char* status, const std::string& code,
                const std::string& detail) {
    res->writeStatus(status)
       ->writeHeader("Content-Type", "application/json")
       ->end(json({{"error", code}, {"detail", detail}}).dump());
}

/**
 * @brief Resolve the session to a non-guest account, or write 401/403.
 *
 * A verified token without a `users` row is treated like a guest: there is
 * nothing to read and nothing to write for it.
 */
std::optional<std::string> RequireAccount(
    AppResponse* res, AppRequest* req, const uni::economy::EconomyService& economy,
    const char* guest_detail) {
    const std::optional<std::string> token = SessionToken(req);
    if (!token) {
        res->writeStatus("401 Unauthorized")->end();
        return std::nullopt;
    }

    auto payload = AuthService::VerifyToken(*token);
    if (!payload) {
        res->writeStatus("401 Unauthorized")->end();
        return std::nullopt;
    }

    if (IsGuest(payload->username) || !economy.Balance(payload->username)) {
        WriteError(res, "403 Forbidden", "guest", guest_detail);
        return std::nullopt;
    }

    // INFO: An unverified account can play, but it does not own a wallet or a
    //       loadout yet; letting it write kept entitlements and purchases
    //       outside the verification promise.
    if (!AuthService::IsFullMember(payload->username)) {
        WriteError(res, "403 Forbidden", "guest",
                   "verify your email address first");
        return std::nullopt;
    }
    return payload->username;
}

/** @brief Read a capped `{ item }` body and hand the id to `next`. */
void ReadItemBody(AppResponse* res,
                  std::function<void(const std::string&)> next) {
    http::ReadBody(res, kReadBodyCapBytes,
                   [res, next = std::move(next)](const std::string& body) {
        if (body.size() > kMaxWriteBytes) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "wishlist body too large");
            return;
        }

        const json request = json::parse(body, nullptr, false);
        if (request.is_discarded() || !request.is_object() ||
            !request.contains("item") || !request["item"].is_string()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "body must be {item}");
            return;
        }

        const std::string item = request["item"].get<std::string>();
        if (item.empty()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "item must be non-empty");
            return;
        }
        next(item);
    });
}

/**
 * @brief Read a capped `{ slot, item }` body and hand both to `next`.
 *
 * `item` is a non-empty id, or `null` to clear the slot back to the default
 * look; a missing `item` is rejected.
 */
void ReadCosmeticBody(
    AppResponse* res,
    std::function<void(const std::string&, const std::optional<std::string>&)>
        next) {
    http::ReadBody(res, kReadBodyCapBytes,
                   [res, next = std::move(next)](const std::string& body) {
        if (body.size() > kMaxWriteBytes) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "cosmetic body too large");
            return;
        }

        const json request = json::parse(body, nullptr, false);
        const bool has_item = request.is_object() && request.contains("item");
        const bool item_is_id = has_item && request["item"].is_string();
        const bool item_is_clear = has_item && request["item"].is_null();
        if (request.is_discarded() || !request.is_object() ||
            !request.contains("slot") || !request["slot"].is_string() ||
            !(item_is_id || item_is_clear)) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "body must be {slot, item}");
            return;
        }

        const std::string slot = request["slot"].get<std::string>();
        std::optional<std::string> item;
        if (item_is_id) item = request["item"].get<std::string>();
        if (slot.empty() || (item.has_value() && item->empty())) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "slot and item must be non-empty");
            return;
        }
        if (!uni::economy::IsEquippableCosmeticSlot(slot)) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "slot must be card_face, card_back, playmat or background");
            return;
        }
        next(slot, item);
    });
}

/** @brief The caller's wishlist as the API serializes it. */
json WishlistJson(const uni::economy::EconomyService& economy,
                  const std::string& username) {
    json items = json::array();
    for (const std::string& id : economy.Wishlist(username)) {
        items.push_back(id);
    }
    return json{{"items", items}};
}

/** @brief Every equippable cosmetic slot, `null` for the default look. */
json CosmeticSlotsJson(const uni::economy::EconomyService& economy,
                       const std::string& username) {
    json slots = json::object();
    for (std::string_view slot : uni::economy::EquippableCosmeticSlots()) {
        const std::optional<std::string> item =
            economy.Cosmetic(username, std::string(slot));
        slots[std::string(slot)] = item ? json(*item) : json(nullptr);
    }
    return json{{"slots", slots}};
}

/** @brief One decimal query parameter, or `fallback` when absent/invalid. */
int QueryInt(AppRequest* req, std::string_view key, int fallback) {
    const std::string_view raw = req->getQuery(key);
    if (raw.empty()) return fallback;

    int value = 0;
    const auto [ptr, ec] =
        std::from_chars(raw.data(), raw.data() + raw.size(), value);
    if (ec != std::errc() || ptr != raw.data() + raw.size()) return fallback;
    return value;
}

/** @brief One ledger row as the read API serializes it. */
json LedgerJson(const uni::economy::LedgerRow& row) {
    return json{{"amount", row.amount},
                {"source", row.source},
                {"ref", row.ref},
                {"created_at", row.created_at}};
}

/** @brief The status, code and detail a `BuyStatus` maps to on the wire. */
struct BuyError {
    const char* status;
    const char* code;
    const char* detail;
};

/** @brief Map a non-`kOk` buy status; `kOk` is handled by the caller. */
BuyError BuyErrorFor(uni::economy::BuyStatus status) {
    using uni::economy::BuyStatus;
    switch (status) {
        case BuyStatus::kInsufficient:
            return {"402 Payment Required", "insufficient_cash",
                    "not enough cash for this item"};
        case BuyStatus::kUnknownItem:
            return {"404 Not Found", "unknown_item",
                    "no such item in the catalogue"};
        case BuyStatus::kAlreadyOwned:
            return {"409 Conflict", "already_owned",
                    "the item is already owned"};
        case BuyStatus::kNotAvailable:
            return {"410 Gone", "not_available",
                    "the item is not for sale right now"};
        case BuyStatus::kNoAccount:
            return {"403 Forbidden", "guest", "guests cannot buy items"};
        case BuyStatus::kPriceChanged:
            return {"409 Conflict", "price_changed",
                    "the price changed since it was shown"};
        case BuyStatus::kInternal:
            return {"500 Internal Server Error", "internal",
                    "the purchase could not be completed, nothing was charged"};
        case BuyStatus::kOk:
            break;
    }
    return {"500 Internal Server Error", "internal", "unknown buy status"};
}

/** @brief The status, code and extra field a non-`kOk` grant maps to. */
json GrantErrorBody(const uni::economy::GrantResult& result) {
    using uni::economy::GrantStatus;
    switch (result.status) {
        case GrantStatus::kCooldown:
            return {{"error", "cooldown"},
                    {"detail", "this reward is cooling down"},
                    {"retry_at", result.retry_at}};
        case GrantStatus::kDailyCap:
            return {{"error", "daily_cap"},
                    {"detail", "today's limit for this reward is reached"},
                    {"resets_at", result.resets_at}};
        case GrantStatus::kNoAccount:
            return {{"error", "guest"}, {"detail", "guests cannot claim Blanks"}};
        case GrantStatus::kOk:
            break;
    }
    return {{"error", "internal"}, {"detail", "unknown grant status"}};
}

/** @brief The HTTP status line for a non-`kOk` grant. */
const char* GrantHttpStatus(uni::economy::GrantStatus status) {
    return status == uni::economy::GrantStatus::kNoAccount
               ? "403 Forbidden"
               : "429 Too Many Requests";
}

}  // namespace

EconomyController::EconomyController(HttpRouter& router,
                                     uni::economy::EconomyService& economy,
                                     const uni::avatar::Catalogue& catalogue,
                                     const uni::economy::BlanksRegistry& blanks)
    : economy_(economy), catalogue_(catalogue), blanks_(blanks) {
    router.Get("/economy/blanks", [this](AppResponse* res, AppRequest* req) {
        HandleGetBlanks(res, req);
    });

    router.Post("/economy/blanks/claim",
                [this](AppResponse* res, AppRequest* req) {
        HandleClaimBlanks(res, req);
    });

    router.Get("/economy/me", [this](AppResponse* res, AppRequest* req) {
        HandleGetMe(res, req);
    });

    router.Post("/shop/buy", [this](AppResponse* res, AppRequest* req) {
        HandleBuy(res, req);
    });

    router.Get("/shop/wishlist", [this](AppResponse* res, AppRequest* req) {
        HandleGetWishlist(res, req);
    });

    router.Post("/shop/wishlist", [this](AppResponse* res, AppRequest* req) {
        HandleAddWishlist(res, req);
    });

    router.Delete("/shop/wishlist", [this](AppResponse* res, AppRequest* req) {
        HandleRemoveWishlist(res, req);
    });

    router.Get("/shop/popular", [this](AppResponse* res, AppRequest* req) {
        HandlePopular(res, req);
    });

    router.Get("/cosmetics/me", [this](AppResponse* res, AppRequest* req) {
        HandleGetCosmetics(res, req);
    });

    router.Put("/cosmetics/me", [this](AppResponse* res, AppRequest* req) {
        HandlePutCosmetics(res, req);
    });
}

void EconomyController::HandleGetMe(AppResponse* res, AppRequest* req) {
    const std::optional<std::string> token = SessionToken(req);
    if (!token) {
        res->writeStatus("401 Unauthorized")->end();
        return;
    }

    auto payload = AuthService::VerifyToken(*token);
    if (!payload) {
        res->writeStatus("401 Unauthorized")->end();
        return;
    }

    if (IsGuest(payload->username)) {
        WriteError(res, "403 Forbidden", "guest", "guests have no balance");
        return;
    }

    const std::optional<std::int64_t> balance = economy_.Balance(payload->username);
    if (!balance) {
        // INFO: A verified token with no `users` row is treated like a guest:
        //       there is nothing to read and no balance to spend.
        WriteError(res, "403 Forbidden", "guest", "guests have no balance");
        return;
    }

    json owned = json::array();
    for (const std::string& id : economy_.Owned(payload->username)) {
        owned.push_back(id);
    }

    json ledger = json::array();
    for (const uni::economy::LedgerRow& row :
         economy_.Recent(payload->username, 50)) {
        ledger.push_back(LedgerJson(row));
    }

    res->writeHeader("Content-Type", "application/json")
       ->end(json({{"balance", *balance}, {"owned", owned}, {"ledger", ledger}})
                 .dump());
}

void EconomyController::HandleGetBlanks(AppResponse* res, AppRequest* req) {
    const std::optional<std::string> username =
        RequireAccount(res, req, economy_, "guests cannot claim Blanks");
    if (!username) return;

    const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
    json providers = json::array();
    for (const uni::economy::BlanksProviderRule* provider : blanks_.Enabled()) {
        const std::optional<uni::economy::RewardState> state =
            economy_.RewardStatus(*username, provider->reward, now);
        if (!state) continue;
        providers.push_back({{"id", provider->id},
                             {"reward", provider->reward.amount},
                             {"cooldown_s", provider->reward.cooldown_s},
                             {"daily_cap", provider->reward.daily_cap},
                             {"claims_today", state->claims_today},
                             {"next_at", state->next_at},
                             {"resets_at", state->resets_at}});
    }

    res->writeHeader("Content-Type", "application/json")
       ->end(json({{"providers", providers}, {"now", now}}).dump());
}

void EconomyController::HandleClaimBlanks(AppResponse* res, AppRequest* req) {
    const std::optional<std::string> username =
        RequireAccount(res, req, economy_, "guests cannot claim Blanks");
    if (!username) return;

    http::ReadBody(res, kReadBodyCapBytes,
                   [this, res, username = *username](const std::string& body) {
        if (body.size() > kMaxWriteBytes) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "claim body too large");
            return;
        }

        const json request = json::parse(body, nullptr, false);
        if (request.is_discarded() || !request.is_object() ||
            !request.contains("provider") || !request["provider"].is_string() ||
            !request.contains("request_id") ||
            !request["request_id"].is_string() ||
            (request.contains("proof") && !request["proof"].is_null() &&
             !request["proof"].is_string())) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "body must be {provider, request_id, proof?}");
            return;
        }

        const std::string provider_id = request["provider"].get<std::string>();
        const std::string request_id = request["request_id"].get<std::string>();
        const std::string proof = request.contains("proof") &&
                                          request["proof"].is_string()
                                      ? request["proof"].get<std::string>()
                                      : std::string();
        if (provider_id.empty() || request_id.empty()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "provider and request_id must be non-empty");
            return;
        }

        const uni::economy::BlanksProviderRule* provider =
            blanks_.Find(provider_id);
        if (provider == nullptr) {
            WriteError(res, "404 Not Found", "unknown_provider",
                       "no such Blanks provider");
            return;
        }
        if (!provider->enabled) {
            WriteError(res, "403 Forbidden", "provider_disabled",
                       "this Blanks provider is not available");
            return;
        }
        if (provider->verifier == nullptr || !provider->verifier->Verify(proof)) {
            WriteError(res, "403 Forbidden", "unverified",
                       "the claim could not be verified");
            return;
        }

        const uni::economy::GrantResult result = economy_.GrantReward(
            username, provider->reward, request_id,
            static_cast<std::int64_t>(std::time(nullptr)));
        if (result.status != uni::economy::GrantStatus::kOk) {
            res->writeStatus(GrantHttpStatus(result.status))
               ->writeHeader("Content-Type", "application/json")
               ->end(GrantErrorBody(result).dump());
            return;
        }

        res->writeHeader("Content-Type", "application/json")
           ->end(json({{"balance", result.balance},
                       {"reward", provider->reward.amount},
                       {"provider", provider->id}})
                     .dump());
    });
}

void EconomyController::HandleBuy(AppResponse* res, AppRequest* req) {
    const std::optional<std::string> token = SessionToken(req);
    if (!token) {
        res->writeStatus("401 Unauthorized")->end();
        return;
    }

    auto payload = AuthService::VerifyToken(*token);
    if (!payload) {
        res->writeStatus("401 Unauthorized")->end();
        return;
    }

    if (IsGuest(payload->username)) {
        WriteError(res, "403 Forbidden", "guest", "guests cannot buy items");
        return;
    }

    const std::string username = payload->username;
    http::ReadBody(res, kReadBodyCapBytes,
                   [this, res, username](const std::string& body) {
        if (body.size() > kMaxBuyBytes) {
            WriteError(res, "400 Bad Request", "bad_json", "buy body too large");
            return;
        }

        const json request = json::parse(body, nullptr, false);
        if (request.is_discarded() || !request.is_object() ||
            !request.contains("item") || !request["item"].is_string() ||
            !request.contains("request_id") ||
            !request["request_id"].is_string()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "body must be {item, request_id}");
            return;
        }

        const std::string item = request["item"].get<std::string>();
        const std::string request_id = request["request_id"].get<std::string>();
        if (item.empty() || request_id.empty()) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "item and request_id must be non-empty");
            return;
        }

        std::optional<int> expected_price;
        const auto expected_node = request.find("expected_price");
        if (expected_node != request.end() && !expected_node->is_null()) {
            if (!expected_node->is_number_integer() ||
                expected_node->get<std::int64_t>() < 0 ||
                expected_node->get<std::int64_t>() > kMaxExpectedPrice) {
                WriteError(res, "400 Bad Request", "bad_json",
                           "expected_price must be a non-negative integer");
                return;
            }
            expected_price = expected_node->get<int>();
        }

        const uni::economy::BuyResult result = economy_.Buy(
            username, item, request_id, static_cast<std::int64_t>(std::time(nullptr)),
            expected_price);
        if (result.status == uni::economy::BuyStatus::kPriceChanged) {
            res->writeStatus("409 Conflict")
               ->writeHeader("Content-Type", "application/json")
               ->end(json({{"error", "price_changed"},
                           {"detail", "the price changed since it was shown"},
                           {"price", result.price}})
                         .dump());
            return;
        }
        if (result.status != uni::economy::BuyStatus::kOk) {
            const BuyError error = BuyErrorFor(result.status);
            WriteError(res, error.status, error.code, error.detail);
            return;
        }

        res->writeHeader("Content-Type", "application/json")
           ->end(json({{"balance", result.balance}, {"item", item}}).dump());
    });
}

void EconomyController::HandleGetWishlist(AppResponse* res, AppRequest* req) {
    const std::optional<std::string> username =
        RequireAccount(res, req, economy_, "guests cannot use the wishlist");
    if (!username) return;

    res->writeHeader("Content-Type", "application/json")
       ->end(WishlistJson(economy_, *username).dump());
}

void EconomyController::HandleAddWishlist(AppResponse* res, AppRequest* req) {
    const std::optional<std::string> username =
        RequireAccount(res, req, economy_, "guests cannot use the wishlist");
    if (!username) return;

    ReadItemBody(res, [this, res, username = *username](
                          const std::string& item) {
        const uni::avatar::Item* entry = catalogue_.FindItem(item);
        if (entry == nullptr) {
            WriteError(res, "404 Not Found", "unknown_item",
                       "no such item in the catalogue");
            return;
        }
        if (entry->hidden) {
            WriteError(res, "404 Not Found", "not_available",
                       "the item is hidden");
            return;
        }
        if (!economy_.AddWishlist(username, item)) {
            WriteError(res, "500 Internal Server Error", "internal",
                       "could not update the wishlist");
            return;
        }
        res->writeHeader("Content-Type", "application/json")
           ->end(WishlistJson(economy_, username).dump());
    });
}

void EconomyController::HandleRemoveWishlist(AppResponse* res, AppRequest* req) {
    const std::optional<std::string> username =
        RequireAccount(res, req, economy_, "guests cannot use the wishlist");
    if (!username) return;

    ReadItemBody(res, [this, res, username = *username](
                          const std::string& item) {
        if (catalogue_.FindItem(item) == nullptr) {
            WriteError(res, "404 Not Found", "unknown_item",
                       "no such item in the catalogue");
            return;
        }
        if (!economy_.RemoveWishlist(username, item)) {
            WriteError(res, "500 Internal Server Error", "internal",
                       "could not update the wishlist");
            return;
        }
        res->writeHeader("Content-Type", "application/json")
           ->end(WishlistJson(economy_, username).dump());
    });
}

void EconomyController::HandlePopular(AppResponse* res, AppRequest* req) {
    const std::optional<std::string> username =
        RequireAccount(res, req, economy_, "guests cannot browse the shop");
    if (!username) return;

    const int days = std::clamp(QueryInt(req, "days", 7), 1, 90);
    const int limit = std::clamp(QueryInt(req, "limit", 12), 1, 50);

    json items = json::array();
    for (const uni::economy::PopularItem& row : economy_.Popular(days, limit)) {
        items.push_back(json{{"item", row.item_id},
                             {"purchases", row.purchases},
                             {"wishlists", row.wishlists}});
    }
    res->writeHeader("Content-Type", "application/json")
       ->end(json({{"days", days}, {"items", items}}).dump());
}

void EconomyController::HandleGetCosmetics(AppResponse* res, AppRequest* req) {
    const std::optional<std::string> username =
        RequireAccount(res, req, economy_, "guests cannot equip cosmetics");
    if (!username) return;

    res->writeHeader("Content-Type", "application/json")
       ->end(CosmeticSlotsJson(economy_, *username).dump());
}

void EconomyController::HandlePutCosmetics(AppResponse* res, AppRequest* req) {
    const std::optional<std::string> username =
        RequireAccount(res, req, economy_, "guests cannot equip cosmetics");
    if (!username) return;

    ReadCosmeticBody(res, [this, res, username = *username](
                              const std::string& slot,
                              const std::optional<std::string>& requested) {
        if (!requested.has_value()) {
            if (!economy_.ClearCosmetic(username, slot)) {
                WriteError(res, "500 Internal Server Error", "internal",
                           "could not clear the cosmetic");
                return;
            }
            res->writeHeader("Content-Type", "application/json")
               ->end(CosmeticSlotsJson(economy_, username).dump());
            return;
        }

        const std::string& item = *requested;
        const uni::avatar::Item* entry = catalogue_.FindItem(item);
        if (entry == nullptr) {
            WriteError(res, "404 Not Found", "unknown_item",
                       "no such item in the catalogue");
            return;
        }
        if (entry->slot != slot) {
            WriteError(res, "400 Bad Request", "bad_json",
                       "the item does not fit that slot");
            return;
        }
        if (!economy_.OwnsItem(username, item)) {
            WriteError(res, "404 Not Found", "not_owned",
                       "the item is not owned");
            return;
        }
        if (!economy_.SetCosmetic(username, slot, item)) {
            WriteError(res, "500 Internal Server Error", "internal",
                       "could not equip the cosmetic");
            return;
        }
        res->writeHeader("Content-Type", "application/json")
           ->end(CosmeticSlotsJson(economy_, username).dump());
    });
}
