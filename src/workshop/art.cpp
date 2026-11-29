#include "workshop/art.hpp"

#include <common/crypto_hash.hpp>

#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <unordered_set>

namespace workshop {
namespace {

constexpr unsigned char kPngSignature[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
constexpr std::size_t kSignatureBytes = sizeof(kPngSignature);
constexpr std::size_t kChunkOverheadBytes = 12;  // length, type, crc
constexpr std::size_t kHeaderChunkBytes = 13;
constexpr int kMaxPngSide = 1024;

constexpr unsigned char kTypeGray = 0;
constexpr unsigned char kTypeRgb = 2;
constexpr unsigned char kTypePalette = 3;
constexpr unsigned char kTypeGrayAlpha = 4;
constexpr unsigned char kTypeRgba = 6;

std::uint32_t ReadBigEndian(const unsigned char* at) {
    return (std::uint32_t{at[0]} << 24) | (std::uint32_t{at[1]} << 16) |
           (std::uint32_t{at[2]} << 8) | std::uint32_t{at[3]};
}

int ChannelsOf(unsigned char colour_type) {
    switch (colour_type) {
        case kTypeGray: return 1;
        case kTypeRgb: return 3;
        case kTypePalette: return 1;
        case kTypeGrayAlpha: return 2;
        case kTypeRgba: return 4;
        default: return 0;
    }
}

int PaethPredictor(int left, int up, int up_left) {
    const int estimate = left + up - up_left;
    const int to_left = std::abs(estimate - left);
    const int to_up = std::abs(estimate - up);
    const int to_up_left = std::abs(estimate - up_left);
    if (to_left <= to_up && to_left <= to_up_left) return left;
    return to_up <= to_up_left ? up : up_left;
}

/** @brief Undo the per-row filters in place. `rows` holds filter byte + row. */
bool Unfilter(std::string& rows, std::size_t row_bytes, int height,
              std::size_t pixel_bytes) {
    const std::size_t stride = row_bytes + 1;
    for (int y = 0; y < height; ++y) {
        auto* row = reinterpret_cast<unsigned char*>(rows.data()) + y * stride;
        const unsigned char filter = row[0];
        unsigned char* cur = row + 1;
        const unsigned char* prev = y > 0 ? row - stride + 1 : nullptr;
        for (std::size_t i = 0; i < row_bytes; ++i) {
            const int left = i >= pixel_bytes ? cur[i - pixel_bytes] : 0;
            const int up = prev ? prev[i] : 0;
            const int up_left = (prev && i >= pixel_bytes) ? prev[i - pixel_bytes] : 0;
            int predicted = 0;
            switch (filter) {
                case 0: predicted = 0; break;
                case 1: predicted = left; break;
                case 2: predicted = up; break;
                case 3: predicted = (left + up) / 2; break;
                case 4: predicted = PaethPredictor(left, up, up_left); break;
                default: return false;
            }
            cur[i] = static_cast<unsigned char>(cur[i] + predicted);
        }
    }
    return true;
}

bool EndsWith(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() &&
           text.substr(text.size() - suffix.size()) == suffix;
}

/** @brief `workshop/gallery/NN.png` with a two-digit NN. */
bool IsGalleryPath(std::string_view path) {
    const std::string_view prefix = kGalleryPrefix;
    if (!path.starts_with(prefix)) return false;
    const std::string_view name = path.substr(prefix.size());
    return name.size() == 6 && std::isdigit(static_cast<unsigned char>(name[0])) &&
           std::isdigit(static_cast<unsigned char>(name[1])) && EndsWith(name, ".png");
}

VoidResult CheckImage(const BundleFile& file, int width, int height) {
    if (file.bytes.size() > kMaxArtBytes) {
        return std::unexpected(Error::BadRequest(file.path + ": too_large (max 64 KB)"));
    }
    const auto info = InspectPng(file.bytes);
    if (!info) {
        return std::unexpected(Error::BadRequest(file.path + ": " + info.error().message));
    }
    if (info->width != width || info->height != height) {
        return std::unexpected(Error::BadRequest(
            file.path + ": wrong_size (need " + std::to_string(width) + "x" +
            std::to_string(height) + ", got " + std::to_string(info->width) + "x" +
            std::to_string(info->height) + ")"));
    }
    if (info->colours > kMaxArtColours) {
        return std::unexpected(Error::BadRequest(
            file.path + ": too_many_colours (max " + std::to_string(kMaxArtColours) +
            ", got " + std::to_string(info->colours) + ")"));
    }
    return {};
}

}  // namespace

Result<PngInfo> InspectPng(std::string_view bytes) {
    const auto bad = [](const char* detail) {
        return std::unexpected(Error::BadRequest(std::string("bad_png (") + detail + ")"));
    };
    if (bytes.size() < kSignatureBytes ||
        std::memcmp(bytes.data(), kPngSignature, kSignatureBytes) != 0) {
        return bad("not a PNG");
    }
    const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
    std::size_t at = kSignatureBytes;
    bool have_header = false;
    bool have_end = false;
    unsigned char depth = 0;
    unsigned char colour_type = 0;
    int width = 0;
    int height = 0;
    std::string compressed;
    while (at + kChunkOverheadBytes <= bytes.size()) {
        const std::uint32_t length = ReadBigEndian(data + at);
        const std::size_t body = at + 8;
        if (length > bytes.size() || body + length + 4 > bytes.size()) {
            return bad("truncated chunk");
        }
        const char* type = bytes.data() + at + 4;
        const uLong expected_crc = ReadBigEndian(data + body + length);
        const uLong actual_crc = crc32(crc32(0L, Z_NULL, 0),
                                       data + at + 4, static_cast<uInt>(length + 4));
        if (expected_crc != actual_crc) return bad("chunk crc");
        if (std::memcmp(type, "IHDR", 4) == 0) {
            if (length != kHeaderChunkBytes) return bad("header size");
            const std::uint32_t raw_width = ReadBigEndian(data + body);
            const std::uint32_t raw_height = ReadBigEndian(data + body + 4);
            if (raw_width == 0 || raw_height == 0 || raw_width > kMaxPngSide ||
                raw_height > kMaxPngSide) {
                return bad("size out of range");
            }
            width = static_cast<int>(raw_width);
            height = static_cast<int>(raw_height);
            depth = data[body + 8];
            colour_type = data[body + 9];
            if (data[body + 10] != 0 || data[body + 11] != 0) return bad("method");
            if (data[body + 12] != 0) return bad("interlaced");
            have_header = true;
        } else if (std::memcmp(type, "acTL", 4) == 0) {
            return bad("animated");
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            compressed.append(bytes.data() + body, length);
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            have_end = true;
            break;
        }
        at = body + length + 4;
    }
    if (!have_header || !have_end || compressed.empty()) return bad("missing chunk");

    const int channels = ChannelsOf(colour_type);
    const bool palette = colour_type == kTypePalette;
    const bool depth_ok = palette ? (depth == 1 || depth == 2 || depth == 4 || depth == 8)
                                  : depth == 8;
    if (channels == 0 || !depth_ok) return bad("unsupported format");

    const std::size_t bits_per_pixel = static_cast<std::size_t>(channels) * depth;
    const std::size_t row_bytes = (static_cast<std::size_t>(width) * bits_per_pixel + 7) / 8;
    const std::size_t pixel_bytes = std::max<std::size_t>(1, bits_per_pixel / 8);
    std::string rows(static_cast<std::size_t>(height) * (row_bytes + 1), '\0');
    uLongf produced = static_cast<uLongf>(rows.size());
    if (uncompress(reinterpret_cast<Bytef*>(rows.data()), &produced,
                   reinterpret_cast<const Bytef*>(compressed.data()),
                   static_cast<uLong>(compressed.size())) != Z_OK ||
        produced != rows.size()) {
        return bad("pixel data");
    }
    if (!Unfilter(rows, row_bytes, height, pixel_bytes)) return bad("filter");

    std::unordered_set<std::uint32_t> seen;
    const auto* pixels = reinterpret_cast<const unsigned char*>(rows.data());
    for (int y = 0; y < height; ++y) {
        const unsigned char* row = pixels + y * (row_bytes + 1) + 1;
        for (int x = 0; x < width; ++x) {
            std::uint32_t key = 0;
            if (palette) {
                const std::size_t bit = static_cast<std::size_t>(x) * depth;
                const unsigned shift = 8 - depth - static_cast<unsigned>(bit % 8);
                key = (row[bit / 8] >> shift) & ((1u << depth) - 1u);
            } else {
                for (int c = 0; c < channels; ++c) {
                    key = (key << 8) | row[static_cast<std::size_t>(x) * channels + c];
                }
            }
            seen.insert(key);
        }
    }
    return PngInfo{width, height, seen.size()};
}

Result<BundleArt> ValidateBundleArt(const Bundle& bundle) {
    BundleArt art;
    std::vector<const BundleFile*> gallery;
    for (const BundleFile& file : bundle.files) {
        if (file.path == kCapsulePath) {
            if (auto checked = CheckImage(file, kCapsuleWidth, kCapsuleHeight); !checked) {
                return std::unexpected(checked.error());
            }
            art.capsule_hash = Sha256Hex(file.bytes);
        } else if (IsGalleryPath(file.path)) {
            gallery.push_back(&file);
        }
    }
    if (gallery.size() > kMaxGalleryImages) {
        return std::unexpected(Error::BadRequest(
            std::string(kGalleryPrefix) + ": too_many_images (max " +
            std::to_string(kMaxGalleryImages) + ")"));
    }
    std::sort(gallery.begin(), gallery.end(),
              [](const BundleFile* a, const BundleFile* b) { return a->path < b->path; });
    for (const BundleFile* file : gallery) {
        if (auto checked = CheckImage(*file, kGalleryWidth, kGalleryHeight); !checked) {
            return std::unexpected(checked.error());
        }
        art.gallery_hashes.push_back(Sha256Hex(file->bytes));
    }
    return art;
}

const BundleFile* FindArtFile(const Bundle& bundle, std::string_view hash) {
    if (hash.empty()) return nullptr;
    for (const BundleFile& file : bundle.files) {
        if (file.path != kCapsulePath && !IsGalleryPath(file.path)) continue;
        if (Sha256Hex(file.bytes) == hash) return &file;
    }
    return nullptr;
}

}  // namespace workshop
