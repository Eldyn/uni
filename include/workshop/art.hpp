#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include <result.hpp>
#include <workshop/bundle.hpp>

/**
 * @file art.hpp
 * @brief Workshop bundle art: one capsule and a small gallery of pixel PNGs.
 *
 * The check runs on upload. It reads the PNG header and counts the colours the
 * pixels use, so a photo or an upscaled blur fails before it is stored.
 */

namespace workshop {

inline constexpr const char* kCapsulePath = "workshop/capsule.png";
inline constexpr const char* kGalleryPrefix = "workshop/gallery/";
inline constexpr int kCapsuleWidth = 160;
inline constexpr int kCapsuleHeight = 90;
inline constexpr int kGalleryWidth = 320;
inline constexpr int kGalleryHeight = 180;
inline constexpr std::size_t kMaxGalleryImages = 6;
inline constexpr std::size_t kMaxArtBytes = 64 * 1024;
inline constexpr std::size_t kMaxArtColours = 32;

struct PngInfo {
    int width = 0;
    int height = 0;
    std::size_t colours = 0;
};

/**
 * @brief Read one PNG and count the distinct colours its pixels use.
 *
 * Accepts non-interlaced images with 8-bit channels, or palette images of
 * 1, 2, 4 or 8 bits. Animated PNG (an `acTL` chunk) and anything else fails.
 */
Result<PngInfo> InspectPng(std::string_view bytes);

/** @brief Content hashes of the art a bundle carries. */
struct BundleArt {
    std::string capsule_hash;                 // empty: the bundle has none
    std::vector<std::string> gallery_hashes;  // in file name order
};

/**
 * @brief Validate the art files of one bundle.
 *
 * Fails closed with a message that starts with the file path, so the author
 * sees which file broke which limit. A bundle with no art is valid.
 */
Result<BundleArt> ValidateBundleArt(const Bundle& bundle);

/** @brief The bytes of the art file whose content hash is `hash`, if any. */
const BundleFile* FindArtFile(const Bundle& bundle, std::string_view hash);

}  // namespace workshop
