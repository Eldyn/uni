#pragma once
#include <http_router.hpp>
#include <services/user_service.hpp>

/**
 * @file user_controller.hpp
 * @brief HTTP surface for resolving a username to an account.
 *
 *   GET /users/lookup?q=<prefix>&limit=<n>
 *
 * A session is required and it must belong to a verified account, the same
 * gate every Workshop account route uses: a guest token or a missing token
 * cannot enumerate accounts. The reply is
 * `{"results":[{"username":...,"display_name":...}]}`, at most `limit` rows
 * (default 8, never more than 20). Only public identity is returned: no id,
 * email, balance or friendship of a third party.
 */
class UserController {
public:
    UserController(HttpRouter& router, UserService& users);

private:
    void HandleLookup(AppResponse* res, AppRequest* req);

    UserService& users_;
};
