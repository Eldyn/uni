#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include <workshop/art.hpp>
#include <workshop/bundle.hpp>
#include <workshop/object_store.hpp>
#include <workshop/workshop_store.hpp>

/**
 * @file identity.hpp
 * @brief Name, summary, description, credits and art of one Workshop mod.
 *
 * The bundle manifest (`mod.name`, `mod.description`, `mod.author`) gives the
 * defaults at upload time. A row that has none yet gets them at boot.
 */

namespace workshop {

inline constexpr std::size_t kMinNameChars = 3;
inline constexpr std::size_t kMaxNameChars = 48;
inline constexpr std::size_t kMaxSummaryChars = 140;
inline constexpr std::size_t kMaxDescriptionChars = 8000;
inline constexpr std::size_t kMaxCreditsChars = 80;
inline constexpr const char* kNoDescription = "The author wrote no description.";

/** @brief Identity defaults from one bundle manifest and its validated art. */
WorkshopIdentity IdentityFromBundle(const Bundle& bundle, const BundleArt& art);

/** @brief Identity for a row whose bundle cannot be read. */
WorkshopIdentity FallbackIdentity(std::string_view mod_id);

/**
 * @brief Write identity to every row that has none.
 *
 * Opens each stored bundle for its manifest and art. A bundle that is missing,
 * unreadable or fails its art check leaves the fallback identity, so the row
 * still lists and plays. Returns how many rows were written.
 */
std::size_t BackfillIdentity(WorkshopStore& store,
                             const WorkshopObjectStore& objects);

}  // namespace workshop
