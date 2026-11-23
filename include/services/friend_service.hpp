#pragma once
#include <string>
#include <vector>
#include <functional>
#include <result.hpp>
#include <database.hpp>

/**
 * @file friend_service.hpp
 * @brief Domain layer for friend requests and friendships.
 */

/**
 * @struct FriendLists
 * @brief All three friend views for one user, fetched by one query (one
 * `json_object` row with three arrays, parsed on the calling thread).
 */
struct FriendLists {
    std::vector<std::string> friends;
    std::vector<std::string> incoming;
    std::vector<std::string> outgoing;
};

/**
 * @class FriendService
 * @brief Owns the friend-request/accept/remove rules over the `friends` table,
 * independent of the WebSocket wire layer.
 */
class FriendService {
public:
    /**
     * @param db Database to read/write friend rows from.
     */
    explicit FriendService(Database& db = Database::Get());

    /**
     * @brief Called after every successful friendship write.
     *
     * A friends-only Workshop mod becomes visible when a friendship is
     * accepted and invisible when it is removed, so the mod cache must be
     * invalidated on every path, including `RemoveFriend`.
     */
    std::function<void()> on_write;

    /**
     * @brief Sends a friend request from one user to another.
     * Fails with kBadRequest if `from == to`, kConflict if a pending request
     * or friendship already exists between the pair in either direction.
     */
    VoidResult SendRequest(const std::string& from, const std::string& to);

    /**
     * @brief Accepts or declines a pending request addressed to `responder`.
     * Accepting flips the row to status "accepted"; declining deletes it.
     * Fails with kNotFound if no pending request from `requester` to
     * `responder` exists.
     */
    VoidResult RespondToRequest(const std::string& responder, const std::string& requester,
                                bool accept);

    /**
     * @brief Removes an accepted friendship between the two users.
     * Fails with kNotFound if no accepted friendship exists between the pair.
     */
    VoidResult RemoveFriend(const std::string& user, const std::string& other);

    /**
     * @brief Lists the usernames of every accepted friend of `user`.
     */
    Result<std::vector<std::string>> GetFriends(const std::string& user);

    /**
     * @brief Lists the usernames of users who sent `user` a pending request.
     */
    Result<std::vector<std::string>> GetIncomingRequests(const std::string& user);

    /**
     * @brief Lists the usernames `user` has sent a still-pending request to.
     */
    Result<std::vector<std::string>> GetOutgoingRequests(const std::string& user);

    /**
     * @brief Returns friends + incoming + outgoing in a single round trip.
     */
    Result<FriendLists> GetFriendLists(const std::string& user);

private:
    Database& db_;
};
