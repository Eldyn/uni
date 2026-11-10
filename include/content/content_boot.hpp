#pragma once

#include <cstdint>
#include <string>

/**
 * @file content_boot.hpp
 * @brief Start-up selection of the catalogue and rule sets the process serves.
 *
 * Order: the store's `active` version, then `last_good`, then the repo tree
 * (`UNI_AVATAR_CATALOGUE`, default `avatar/catalogue`). Each candidate passes
 * full C++ validation. Only when all fail does the boot abort.
 */

namespace uni::content {

/** @brief What the process booted with, kept for `GET /content/catalogue`. */
struct LiveContent {
    /** 0 when the repo tree is served. */
    std::int64_t content_version = 0;
    /** "active", "last_good" or "repo". */
    std::string source;
    /** The catalogue document in the client shape, as JSON text. */
    std::string catalogue_json;
    /** The rules document, as JSON text. */
    std::string rules_json;
    /** Strong validator: `"cv-<version>-<12 hex of the content hash>"`. */
    std::string etag;
};

/** @brief Select, validate and install the content; read the env defaults. */
void LoadActiveOrFallback();

/** @brief `LoadActiveOrFallback` with explicit folders (the testable form). */
void LoadActiveOrFallback(const std::string& content_dir,
                          const std::string& repo_dir);

/** @brief The content chosen at boot; throws before `LoadActiveOrFallback`. */
const LiveContent& Live();

}  // namespace uni::content
