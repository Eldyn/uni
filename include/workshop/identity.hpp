#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include <workshop/art.hpp>
#include <workshop/bundle.hpp>
#include <workshop/object_store.hpp>
#include <workshop/workshop_store.hpp>

/**
 * Name, summary, description, credits and art of one Workshop mod.
 *
 * The bundle manifest (`mod.name`, `mod.description`, `mod.author`,
 * `mod.tags`) gives the
 * defaults at upload time. A row that has none yet gets them at boot.
 */

namespace workshop {

inline constexpr std::size_t kMinNameChars = 3;
inline constexpr std::size_t kMaxNameChars = 48;
inline constexpr std::size_t kMaxSummaryChars = 140;
inline constexpr std::size_t kMaxDescriptionChars = 8000;
inline constexpr std::size_t kMaxCreditsChars = 80;
inline constexpr std::size_t kMaxTags = 8;
inline constexpr std::size_t kMaxTagChars = 24;
inline constexpr const char* kNoDescription = "The author wrote no description.";
// INFO: a first boot with many old rows must not hold the router back. The
//       backfill writes at most this many rows and continues at the next boot.
inline constexpr std::size_t kBackfillPerBoot = 64;

/** Identity defaults from one bundle manifest and its validated art. */
WorkshopIdentity IdentityFromBundle(const Bundle& bundle, const BundleArt& art);

/** Identity for a row whose bundle cannot be read. */
WorkshopIdentity FallbackIdentity(std::string_view mod_id);

/**
 * Write identity to rows that have none, up to `max_rows` per call.
 *
 * Opens each stored bundle for its manifest and art. A bundle that is missing
 * or fails validation keeps the fallback identity, so the row still lists and
 * plays. A transient read failure leaves the row unbackfilled for the next
 * boot. Returns how many rows were written.
 */
std::size_t BackfillIdentity(WorkshopStore& store,
                             const WorkshopObjectStore& objects,
                             std::size_t max_rows = kBackfillPerBoot);

}  // namespace workshop
