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
    }
    ~FriendFixture() {
        Database::Get().Exec("DELETE FROM users WHERE username LIKE 'friend_test_%';");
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
}
