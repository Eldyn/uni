#pragma once

#include <common/env.hpp>
#include <common/environment.hpp>
#include <nlohmann/json.hpp>

/**
 * @file runtime_config.hpp
 * @brief Feature flags of the running process, with no secret values.
 *
 * Served on the token-gated `/internal/config` route so an operator can see
 * which optional systems a deployment switched on.
 */

inline nlohmann::json BuildRuntimeConfig() {
    const bool workshop_enabled = !Env::Get("UNI_WORKSHOP_DIR", "").empty() &&
                                  !Env::Get("WORKSHOP_BUNDLE_KEY", "").empty();
    return {
        {"production", IsProductionEnvironment()},
        {"workshop_enabled", workshop_enabled},
        {"workshop_dir_set", !Env::Get("UNI_WORKSHOP_DIR", "").empty()},
        {"workshop_key_set", !Env::Get("WORKSHOP_BUNDLE_KEY", "").empty()},
        {"email_mode", Env::Get("EMAIL_MODE", "dev")},
        {"open_signup", Env::Flag("UNI_BETA")},
    };
}
