#pragma once

#include <array>
#include <cstddef>
#include <string_view>

/**
 * @file sound_definition_keys.hpp
 * @brief The key names, limits and closed word lists of the mod sound block.
 *
 * ONE table. The loader, the semantic validator, the asset index and the tests
 * read these names from here. The JSON schema
 * `contract/schemas/assets.schema.json` repeats some of them; a test fails when
 * the schema and this table differ.
 *
 * A sound block lives in an asset bundle index:
 *
 *     "uni:sounds": {
 *       "format_version": "1.0.0",
 *       "cues": {
 *         "apple_bite": {
 *           "takes": [ { "src": "apple_bite.m4a" }, { "src": "apple_bite.ogg" } ],
 *           "gain": 0.8, "pitch_range": [0.97, 1.03], "channel": "board",
 *           "cooldown_ms": 60, "max_concurrent": 3, "priority": 5
 *         } } }
 *
 * A cue id is bare `[a-z0-9_]{1,32}` and is unique across all bundles of a mod.
 * Core sound ids keep the dotted `sfx.*` form. The two namespaces are disjoint
 * by construction: a dot means core, a bare id means a mod cue.
 */

namespace match::modload::sound_keys {

inline constexpr std::string_view kSounds = "uni:sounds";
inline constexpr std::string_view kFormatVersion = "format_version";
inline constexpr std::string_view kCues = "cues";
inline constexpr std::string_view kTakes = "takes";
inline constexpr std::string_view kSrc = "src";
inline constexpr std::string_view kGain = "gain";
inline constexpr std::string_view kPitchRange = "pitch_range";
inline constexpr std::string_view kChannel = "channel";
inline constexpr std::string_view kCooldownMs = "cooldown_ms";
inline constexpr std::string_view kMaxConcurrentKey = "max_concurrent";
inline constexpr std::string_view kPriority = "priority";

inline constexpr std::string_view kChannelUi = "ui";
inline constexpr std::string_view kChannelBoard = "board";

/** @brief The accepted audio extensions, primary codec first. */
inline constexpr std::array<std::string_view, 2> kAudioExtensions = {"m4a",
                                                                     "ogg"};

/** @brief The codec names published in `defs`, one per extension. */
inline constexpr std::string_view kCodecAac = "aac";
inline constexpr std::string_view kCodecOpus = "opus";

inline constexpr std::string_view kMimeAac = "audio/mp4";
inline constexpr std::string_view kMimeOpus = "audio/ogg";

inline constexpr std::size_t kMaxCueIdLength = 32;
inline constexpr std::size_t kMaxCuesPerMod = 32;
inline constexpr std::size_t kMaxTakesPerCue = 4;
inline constexpr std::size_t kMaxTakesPerCodec = 2;
inline constexpr std::size_t kMaxAudioFilesPerMod = 128;

inline constexpr std::size_t kMaxAudioFileBytes = 512 * 1024;
inline constexpr std::size_t kMaxCueAudioBytes = 1024 * 1024;
inline constexpr std::size_t kMaxModAudioBytes = 1024 * 1024;

inline constexpr double kMinGain = 0.0;
inline constexpr double kMaxGain = 1.0;
inline constexpr double kMinPitch = 0.5;
inline constexpr double kMaxPitch = 2.0;
inline constexpr int kMinCooldownMs = 0;
inline constexpr int kMaxCooldownMs = 5000;
inline constexpr int kMinConcurrent = 1;
inline constexpr int kMaxConcurrent = 8;
inline constexpr int kMinPriority = 0;
inline constexpr int kMaxPriority = 10;

inline constexpr int kMaxDurationMs = 30'000;
inline constexpr int kMinSampleRateHz = 8'000;
inline constexpr int kMaxSampleRateHz = 48'000;
inline constexpr int kMinChannels = 1;
inline constexpr int kMaxChannels = 2;

/** @brief Defaults of a cue when the key is absent. */
inline constexpr double kDefaultGain = 1.0;
inline constexpr double kDefaultPitchMin = 1.0;
inline constexpr double kDefaultPitchMax = 1.0;
inline constexpr int kDefaultCooldownMs = 0;
inline constexpr int kDefaultConcurrent = 4;
inline constexpr int kDefaultPriority = 5;

/** @brief The cue id shape. A dot always means a core sound id. */
inline constexpr std::string_view kCueIdPattern = "[a-z0-9_]{1,32}";

/** @brief Codes reported by the loader. */
inline constexpr std::string_view kErrShape = "asset.sound.shape";
inline constexpr std::string_view kErrVersion = "asset.sound.version";
inline constexpr std::string_view kErrId = "asset.sound.id";
inline constexpr std::string_view kErrDuplicate = "asset.sound.duplicate";
inline constexpr std::string_view kErrTake = "asset.sound.take";
inline constexpr std::string_view kErrPath = "asset.sound.path";
inline constexpr std::string_view kErrMissing = "asset.sound.missing";
inline constexpr std::string_view kErrExtension = "asset.sound.extension";
inline constexpr std::string_view kErrMagic = "asset.sound.magic";
inline constexpr std::string_view kErrFormat = "asset.sound.format";
inline constexpr std::string_view kErrRate = "asset.sound.rate";
inline constexpr std::string_view kErrChannels = "asset.sound.channels";
inline constexpr std::string_view kErrDuration = "asset.sound.duration";
inline constexpr std::string_view kErrSize = "asset.sound.size";
inline constexpr std::string_view kErrBudget = "asset.sound.budget";
inline constexpr std::string_view kErrCount = "asset.sound.count";
inline constexpr std::string_view kErrValue = "asset.sound.value";

/** @brief Warnings reported by the loader. */
inline constexpr std::string_view kWarnCover = "asset.sound.cover";
inline constexpr std::string_view kWarnSilent = "asset.sound.silent";
inline constexpr std::string_view kWarnSlotForm = "asset.sound.slot_form";
inline constexpr std::string_view kWarnOrphan = "asset.sound.orphan";

/** @brief Codes reported by the semantic validator. */
inline constexpr std::string_view kErrBindingForeign = "binding.sound.foreign";

/** @brief True when `id` matches `[a-z0-9_]{1,32}`. */
constexpr bool IsValidCueId(std::string_view id) {
  if (id.empty() || id.size() > kMaxCueIdLength) return false;
  for (const char ch : id) {
    const bool lower = ch >= 'a' && ch <= 'z';
    const bool digit = ch >= '0' && ch <= '9';
    if (!lower && !digit && ch != '_') return false;
  }
  return true;
}

/** @brief True when `extension` (without the dot) is an accepted audio format. */
constexpr bool IsAudioExtension(std::string_view extension) {
  for (const std::string_view accepted : kAudioExtensions) {
    if (accepted == extension) return true;
  }
  return false;
}

/** @brief The published codec name for an audio extension, empty when not audio. */
constexpr std::string_view CodecForExtension(std::string_view extension) {
  if (extension == "m4a") return kCodecAac;
  if (extension == "ogg") return kCodecOpus;
  return {};
}

/** @brief The MIME type for an audio extension, empty when not audio. */
constexpr std::string_view MimeForExtension(std::string_view extension) {
  if (extension == "m4a") return kMimeAac;
  if (extension == "ogg") return kMimeOpus;
  return {};
}

}  // namespace match::modload::sound_keys
