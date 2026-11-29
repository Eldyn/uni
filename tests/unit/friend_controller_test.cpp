#include <doctest/doctest.h>
#include <controllers/friend_controller.hpp>
#include <services/auth_service.hpp>
#include <database.hpp>
#include <common/payloads.hpp>
#include <common/ws.hpp>
#include <action_router.hpp>
#include "support/fake_broadcaster.hpp"
#include "support/fake_presence_store.hpp"

using json = nlohmann::json;

namespace {
struct FriendFixture {
    FriendFixture() {
        REQUIRE(Database::Get().RunMigrations().has_value());
        Database::Get().Exec("DELETE FROM users WHERE username LIKE 'friend_test_%';");
        Database::Get().Exec(
            "DELETE FROM friends WHERE user_a LIKE 'friend_test_%' OR user_b LIKE 'friend_test_%';");
    }
    ~FriendFixture() {
        Database::Get().Exec("DELETE FROM users WHERE username LIKE 'friend_test_%';");
        Database::Get().Exec(
            "DELETE FROM friends WHERE user_a LIKE 'friend_test_%' OR user_b LIKE 'friend_test_%';");
    }
};
}

TEST_SUITE("FriendController") {
    TEST_CASE("Unverified account cannot send friend requests") {
        FriendFixture f;
        AuthService auth;
        auth.Register("friend_test_unver", "fu@example.com", "password123");
        
        ActionRouter router;
        FakeBroadcaster broadcast;
        FakePresenceStore presence;
        FriendController controller(router, broadcast, presence);
        
        WsContext ctx;
        ctx.socket = nullptr;
        ctx.op_code = uWS::OpCode::TEXT;
        ctx.socket_data = new PerSocketData{"friend_test_unver"};
        
        json msg = {
            {"action", ws::ClientAction::kFriendRequest},
            {"payload", {{"username", "somebody"}}}
        };
        
        router.Dispatch(ctx, msg);
        
        REQUIRE(!broadcast.sent.empty());
        auto resp = json::parse(broadcast.sent.front().payload);
        CHECK(resp["code"] == contract::kErrorCodeStr.at(contract::ErrorCode::kFriendRequestInvalid));
        
        delete ctx.socket_data;
    }

    TEST_CASE("A friendship write invalidates the mod cache") {
        FriendFixture f;
        const std::string sender = "friend_test_writer";
        const std::string target = "friend_test_target";
        AuthService auth;
        REQUIRE(auth.Register(sender, "fw@example.com", "password123").has_value());
        REQUIRE(auth.Register(target, "ft@example.com", "password123").has_value());
        (void)Database::Get().Exec(
            "UPDATE users SET email_verified = 1 WHERE username IN (?, ?);",
            {sender, target});

        ActionRouter router;
        FakeBroadcaster broadcast;
        FakePresenceStore presence;
        FriendController controller(router, broadcast, presence);
        int writes = 0;
        controller.on_write = [&writes] { ++writes; };

        PerSocketData sd;
        sd.username = sender;
        WsContext ctx;
        ctx.socket = nullptr;
        ctx.op_code = uWS::OpCode::TEXT;
        ctx.socket_data = &sd;
        router.Dispatch(ctx, json{{"action", ws::ClientAction::kFriendRequest},
                                  {"username", target}});

        // INFO: a friends-only Workshop mod becomes visible on acceptance, so
        //       every friendship write must invalidate the cached view.
        CHECK(writes == 1);
    }

    // INFO: remove_friend tests share one befriended pair and two opaque
    //       socket keys that the fakes never dereference.
    struct RemoveRig {
        FriendFixture fixture;
        ActionRouter router;
        FakeBroadcaster broadcast;
        FakePresenceStore presence;
        FriendController controller{router, broadcast, presence};
        FriendService friends;
        PerSocketData remover_data;
        WsContext ctx;
        AppWebSocket* remover_socket = reinterpret_cast<AppWebSocket*>(0x10);
        AppWebSocket* removed_socket = reinterpret_cast<AppWebSocket*>(0x20);

        RemoveRig() {
            AuthService auth;
            REQUIRE(auth.Register("friend_test_remover", "fr@example.com", "password123")
                        .has_value());
            REQUIRE(auth.Register("friend_test_removed", "fd@example.com", "password123")
                        .has_value());
            (void)Database::Get().Exec(
                "UPDATE users SET email_verified = 1 WHERE username LIKE 'friend_test_re%';");
            presence.online["friend_test_remover"] = remover_socket;
            presence.online["friend_test_removed"] = removed_socket;
            remover_data.username = "friend_test_remover";
            ctx.socket = remover_socket;
            ctx.op_code = uWS::OpCode::TEXT;
            ctx.socket_data = &remover_data;
        }

        void BecomeFriends() {
            REQUIRE(friends.SendRequest("friend_test_removed", "friend_test_remover")
                        .has_value());
            REQUIRE(friends.RespondToRequest("friend_test_remover", "friend_test_removed", true)
                        .has_value());
        }

        void Remove(const std::string& target) {
            router.Dispatch(ctx, json{{"action", ws::ClientAction::kRemoveFriend},
                                      {"request_id", "r1"},
                                      {"username", target}});
        }

        std::string ErrorCodeOf(const SentFrame& frame) const {
            auto body = json::parse(frame.payload);
            return body.value("code", "");
        }
    };

    TEST_CASE("remove_friend drops the friendship in both directions") {
        RemoveRig rig;
        rig.BecomeFriends();
        rig.Remove("friend_test_removed");

        CHECK(rig.friends.GetFriends("friend_test_remover")->empty());
        CHECK(rig.friends.GetFriends("friend_test_removed")->empty());
    }

    TEST_CASE("remove_friend sends the removed user only a friend_list") {
        RemoveRig rig;
        rig.BecomeFriends();
        rig.Remove("friend_test_removed");

        auto frames = rig.broadcast.FramesFor(rig.removed_socket);
        REQUIRE(frames.size() == 1);
        auto body = json::parse(frames.front().payload);
        CHECK(body["action"] == "friend_list");
        CHECK(body["friends"].empty());
    }

    TEST_CASE("remove_friend answers an unknown user with friend_request_not_found") {
        RemoveRig rig;
        rig.Remove("friend_test_nobody");

        auto frames = rig.broadcast.FramesFor(rig.remover_socket);
        REQUIRE(frames.size() == 1);
        CHECK(rig.ErrorCodeOf(frames.front()) ==
              contract::kErrorCodeStr.at(contract::ErrorCode::kFriendRequestNotFound));
        CHECK(rig.broadcast.FramesFor(rig.removed_socket).empty());
    }

    TEST_CASE("remove_friend answers a non friend with friend_request_not_found") {
        RemoveRig rig;
        rig.Remove("friend_test_removed");

        auto frames = rig.broadcast.FramesFor(rig.remover_socket);
        REQUIRE(frames.size() == 1);
        CHECK(rig.ErrorCodeOf(frames.front()) ==
              contract::kErrorCodeStr.at(contract::ErrorCode::kFriendRequestNotFound));
        CHECK(rig.broadcast.FramesFor(rig.removed_socket).empty());
    }

    TEST_CASE("remove_friend leaves a pending request untouched") {
        RemoveRig rig;
        REQUIRE(rig.friends.SendRequest("friend_test_remover", "friend_test_removed")
                    .has_value());
        rig.Remove("friend_test_removed");

        CHECK(rig.friends.GetOutgoingRequests("friend_test_remover")->size() == 1);
    }

    TEST_CASE("remove_friend repeated is stable: second call errors and changes nothing") {
        RemoveRig rig;
        rig.BecomeFriends();
        rig.Remove("friend_test_removed");
        rig.broadcast.Clear();
        rig.Remove("friend_test_removed");

        auto frames = rig.broadcast.FramesFor(rig.remover_socket);
        REQUIRE(frames.size() == 1);
        CHECK(rig.ErrorCodeOf(frames.front()) ==
              contract::kErrorCodeStr.at(contract::ErrorCode::kFriendRequestNotFound));
        CHECK(rig.broadcast.FramesFor(rig.removed_socket).empty());
        CHECK(rig.friends.GetFriends("friend_test_remover")->empty());
    }

    TEST_CASE("remove_friend invalidates the mod cache once") {
        RemoveRig rig;
        rig.BecomeFriends();
        int writes = 0;
        rig.controller.on_write = [&writes] { ++writes; };
        rig.Remove("friend_test_removed");
        CHECK(writes == 1);
    }

    TEST_CASE("friend_list never carries more than username and online per friend") {
        RemoveRig rig;
        rig.BecomeFriends();
        rig.router.Dispatch(rig.ctx, json{{"action", ws::ClientAction::kFriendListRequest}});

        auto frames = rig.broadcast.FramesFor(rig.remover_socket);
        REQUIRE(!frames.empty());
        auto body = json::parse(frames.back().payload);
        REQUIRE(body["friends"].size() == 1);
        auto entry = body["friends"][0];
        CHECK(entry.size() == 2);
        CHECK(entry.contains("username"));
        CHECK(entry.contains("online"));
        CHECK_FALSE(entry.contains("email"));
    }
}
