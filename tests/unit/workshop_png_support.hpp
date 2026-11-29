#pragma once

#include <zlib.h>

#include <cstdint>
#include <string>

/**
 * @file workshop_png_support.hpp
 * @brief Builds small valid PNGs for the Workshop art tests.
 */

namespace workshop_test {

inline std::string PngChunk(const std::string& type, const std::string& data) {
    std::string out;
    const auto put_u32 = [&out](std::uint32_t value) {
        for (int shift = 24; shift >= 0; shift -= 8) {
            out.push_back(static_cast<char>((value >> shift) & 0xFF));
        }
    };
    put_u32(static_cast<std::uint32_t>(data.size()));
    out += type;
    out += data;
    const std::string checked = type + data;
    put_u32(static_cast<std::uint32_t>(
        crc32(crc32(0L, Z_NULL, 0),
              reinterpret_cast<const Bytef*>(checked.data()),
              static_cast<uInt>(checked.size()))));
    return out;
}

/**
 * @brief An RGB or palette PNG whose pixels use `colours` distinct colours.
 *
 * `padding` adds an ancillary `tEXt` chunk, so a test can reach any file size.
 * `animated` adds an `acTL` chunk before the pixel data.
 */
inline std::string MakePng(int width, int height, int colours,
                           bool palette = false, std::size_t padding = 0,
                           bool animated = false) {
    std::string rows;
    for (int y = 0; y < height; ++y) {
        rows.push_back('\0');  // filter: none
        for (int x = 0; x < width; ++x) {
            const int index = (x + y) % colours;
            if (palette) {
                rows.push_back(static_cast<char>(index));
            } else {
                rows.push_back(static_cast<char>(index * 7));
                rows.push_back(static_cast<char>(index * 3));
                rows.push_back(static_cast<char>(index * 5));
            }
        }
    }
    uLongf packed_size = compressBound(static_cast<uLong>(rows.size()));
    std::string packed(packed_size, '\0');
    compress2(reinterpret_cast<Bytef*>(packed.data()), &packed_size,
              reinterpret_cast<const Bytef*>(rows.data()),
              static_cast<uLong>(rows.size()), Z_BEST_COMPRESSION);
    packed.resize(packed_size);

    std::string header;
    const auto put_u32 = [&header](std::uint32_t value) {
        for (int shift = 24; shift >= 0; shift -= 8) {
            header.push_back(static_cast<char>((value >> shift) & 0xFF));
        }
    };
    put_u32(static_cast<std::uint32_t>(width));
    put_u32(static_cast<std::uint32_t>(height));
    header.push_back('\x08');                       // bit depth
    header.push_back(palette ? '\x03' : '\x02');    // colour type
    header.append("\0\0\0", 3);                     // compression, filter, interlace

    std::string png("\x89PNG\r\n\x1a\n", 8);
    png += PngChunk("IHDR", header);
    if (animated) png += PngChunk("acTL", std::string(8, '\0'));
    if (palette) png += PngChunk("PLTE", std::string(static_cast<std::size_t>(colours) * 3, '\x10'));
    if (padding > 0) png += PngChunk("tEXt", std::string(padding, 'a'));
    png += PngChunk("IDAT", packed);
    png += PngChunk("IEND", "");
    return png;
}

}  // namespace workshop_test
