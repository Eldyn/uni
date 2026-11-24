#pragma once

#include <common/rate_limiter.hpp>
#include <decks/deck_service.hpp>
#include <decks/deck_store.hpp>
#include <http_router.hpp>
#include <nlohmann/json_fwd.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

/**
 * @file deck_controller.hpp
 * @brief The HTTP API for player decks: list, detail, save, copy and share.
 *
 * Every route resolves the deck through `DeckStore::Get(id, viewer)` before it
 * reads a body, so an invisible deck answers exactly like a missing one
 * (design D13). A 403 is only for a visible deck the caller may not act on:
 * a save or copy whose mods the caller does not own.
 *
 * The controller holds no mod loader. Availability and staged mods arrive as
 * injected providers so tests and the server share one seam, and the Workshop
 * union can replace the provider without touching a route.
 */

/**
 * @struct ShareLimit
 * @brief One token bucket for a share-code lookup class.
 *
 * A share code is a bearer secret, so both the client IP and the account are
 * metered. The defaults allow a burst of 10 and then 10 lookups per minute.
 */
struct ShareLimit {
    double capacity       = 10.0;
    double refill_per_sec = 10.0 / 60.0;
};

/** @brief The two independent buckets a share-code route checks. */
struct ShareLimits {
    ShareLimit per_ip;
    ShareLimit per_user;
};

/**
 * @class DeckController
 * @brief Serves the account deck routes over HTTP.
 */
class DeckController {
public:
    /**
     * @brief The mod ids one caller may use (official, owned, entitled).
     *
     * Called once per deck row in a response, so it must be cheap.
     */
    using AvailabilityProvider =
        std::function<std::vector<std::string>(const std::string& username)>;

    /**
     * @brief The mods staged for one caller's resolution, or null.
     *
     * `decks::Resolve` reads the base deck and settings from this list. It is
     * shared rather than copied because a resolution only reads it. `required`
     * names the deck's mods so only those stage.
     */
    using StagedModsProvider = std::function<
        std::shared_ptr<const std::vector<match::modload::LoadedMod>>(
            const std::string& username,
            const std::vector<std::string>& required)>;

    /**
     * @brief A lobby's current configuration as a deck row, for one saver.
     *
     * Used by `POST /decks {lobby_id}`. Returns `kNotFound` when the caller is
     * not in that lobby and `kInvalidInput` when the configuration cannot be
     * rebuilt. The route fills `name`, `description` and `visibility`.
     */
    using LobbyDeckProvider =
        std::function<Result<uni::decks::DeckRow>(int lobby_id,
                                                  const std::string& username)>;

    /**
     * @brief Constructor of the DeckController.
     * Registers every deck route on the provided HttpRouter.
     * @param router The central HTTP router of the application.
     * @param store The deck store the routes read and write.
     * @param available_mods The caller's available mods, for availability and
     *        the save/copy ownership gate.
     * @param staged_mods The mods used to resolve a base deck on create and
     *        update. Empty skips resolution (tests that do not exercise it).
     * @param share_limits The buckets a share-code lookup must pass. Tests
     *        narrow them so a limit is reached without sleeping.
     */
    DeckController(HttpRouter& router, uni::decks::DeckStore& store,
                   AvailabilityProvider available_mods,
                   StagedModsProvider staged_mods = {},
                   ShareLimits share_limits = {});

    /**
     * @brief Injects the lobby configuration source behind `{lobby_id}`.
     *
     * Left null by tests that do not exercise a lobby save; the route then
     * answers 501, as it did before the lobby integration.
     */
    void SetLobbyDeckProvider(LobbyDeckProvider provider) {
        lobby_deck_ = std::move(provider);
    }

private:
    /** @brief One authenticated request: name plus the resolved users row id. */
    struct Viewer {
        std::string username;
        int         user_id = 0;
    };

    /** @brief Register every deck route on `router`. */
    void RegisterRoutes(HttpRouter& router);

    /**
     * @brief Resolve the session, or write the 401/403 answer.
     * @param write True for a write route, which needs a full member.
     * @return The viewer, or nullopt after the response was written.
     */
    std::optional<Viewer> RequireViewer(AppResponse* res, AppRequest* req,
                                        bool write);

    /** @brief `SELECT id FROM users` for `username`; 0 when there is no row. */
    Result<int> UserIdFor(const std::string& username) const;

    /** @brief The username of a user id; empty when unknown. */
    std::string UsernameFor(int user_id) const;

    /**
     * @brief Read a deck the viewer may see.
     * Writes the 404 body for hidden, deleted and missing decks alike.
     */
    std::optional<uni::decks::DeckRow> VisibleDeck(AppResponse* res, int deck_id,
                                                   const Viewer& viewer);

    /** @brief Read a deck the viewer sees and owns; 404 otherwise. */
    std::optional<uni::decks::DeckRow> OwnedDeck(AppResponse* res, int deck_id,
                                                 const Viewer& viewer);

    /** @brief The caller's availability for `deck`. */
    uni::decks::DeckAvailability AvailabilityOf(
        const uni::decks::DeckRow& deck, const std::string& username) const;

    /**
     * @brief Consume one share-lookup token per IP and per account.
     *
     * Runs before the code is even shape-checked, so a throttled caller gets
     * the same 429 whether the code exists or not (design D11 and D13).
     * @return true when both buckets allow the lookup.
     */
    bool AllowShareLookup(AppResponse* res, AppRequest* req,
                          const Viewer& viewer);

    /** @brief Seconds a throttled caller should wait before retrying. */
    int RetryAfterSeconds() const;

    /** @brief Write the slot state the unlock dialog needs. */
    void WriteSlotState(AppResponse* res, const Viewer& viewer);

    /** @brief Write the 403 missing-mods answer. */
    static void WriteMissingMods(AppResponse* res,
                                 const uni::decks::DeckAvailability& availability);

    /** @brief Map a store or service error to its HTTP answer. */
    static void WriteStoreError(AppResponse* res, const Error& error);

    /** @brief Parse a deck payload after the visibility check. */
    std::optional<uni::decks::DeckRow> ParseDeckBody(
        AppResponse* res, const nlohmann::json& body,
        const uni::decks::DeckRow* existing) const;

    /** @brief Resolve the base deck and enforce the card limit, when possible. */
    bool ResolveDeck(AppResponse* res, const uni::decks::DeckRow& deck,
                     const std::string& username);

    /**
     * @brief Gate `deck` on the caller's mods, resolve it, then create it.
     *
     * Shared by a plain create and a `{lobby_id}` save so both enforce the
     * ownership gate (design D7), the card limit and the slot count once.
     */
    void SaveNewDeck(AppResponse* res, const Viewer& viewer,
                     const uni::decks::DeckRow& deck);

    /** @brief Copy `source` into the viewer's slots, if its mods are owned. */
    void CopyInto(AppResponse* res, const uni::decks::DeckRow& source,
                  const Viewer& viewer);

    /** @brief Write `{ "deck": <row> }` with `status`. */
    void WriteDeck(AppResponse* res, const char* status,
                   const uni::decks::DeckRow& row, const Viewer& viewer);

    /** @brief The wire shape of one deck row for `viewer`. */
    nlohmann::json DeckJson(const uni::decks::DeckRow& row, const Viewer& viewer,
                            const std::string& owner,
                            const uni::decks::DeckAvailability& availability) const;

    /** @brief Handler for `GET /decks`. */
    void HandleList(AppResponse* res, AppRequest* req);
    /** @brief Handler for `GET /decks/:id`. */
    void HandleGet(AppResponse* res, AppRequest* req);
    /** @brief Handler for `POST /decks`. */
    void HandleCreate(AppResponse* res, AppRequest* req);
    /** @brief Handler for `PUT /decks/:id`. */
    void HandleUpdate(AppResponse* res, AppRequest* req);
    /** @brief Handler for `DELETE /decks/:id`. */
    void HandleDelete(AppResponse* res, AppRequest* req);
    /** @brief Handler for `POST /decks/:id/visibility`. */
    void HandleSetVisibility(AppResponse* res, AppRequest* req);
    /** @brief Handler for `POST /decks/:id/copy`. */
    void HandleCopy(AppResponse* res, AppRequest* req);
    /** @brief Handler for `POST /decks/:id/share`. */
    void HandleShareMint(AppResponse* res, AppRequest* req);
    /** @brief Handler for `DELETE /decks/:id/share`. */
    void HandleShareRevoke(AppResponse* res, AppRequest* req);
    /** @brief Handler for `GET /decks/shared/:code`. */
    void HandleSharedGet(AppResponse* res, AppRequest* req);
    /** @brief Handler for `POST /decks/shared/:code/copy`. */
    void HandleSharedCopy(AppResponse* res, AppRequest* req);
    /** @brief Handler for `GET /decks/slots`. */
    void HandleSlots(AppResponse* res, AppRequest* req);
    /** @brief Handler for `POST /decks/slots/unlock`. */
    void HandleUnlockSlot(AppResponse* res, AppRequest* req);

    uni::decks::DeckStore& store_;
    AvailabilityProvider   available_mods_;
    StagedModsProvider     staged_mods_;
    LobbyDeckProvider      lobby_deck_;
    ShareLimits            share_limits_;
    RateLimiter            share_ip_limiter_;
    RateLimiter            share_user_limiter_;
    bool                   trust_proxy_ = false;
};
