#pragma once

#include <string_view>

/**
 * @file shader_probe.hpp
 * @brief Structural probe for a mod fragment shader.
 *
 * The probe never compiles GLSL. It proves that the bytes are UTF-8, fit the
 * 64 KiB budget, declare the `vec4 modFragment(vec2, vec4)` entry point and
 * leave the version, extensions, includes and `main` to the engine.
 */

namespace match::modload {

struct ShaderProbeResult {
    bool ok = false;
    /// One of `asset.shader.encoding`, `asset.shader.size` or
    /// `asset.shader.syntax` when `ok` is false.
    std::string_view error;
};

/// @brief Checks the mod-fragment contract without compiling GLSL.
ShaderProbeResult ProbeShader(std::string_view bytes);

}  // namespace match::modload
