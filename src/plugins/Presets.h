#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace livedaw::presets
{
/** A path from UTF-8 text, as the app sends paths (on Windows a plain std::string would be read
    in the local code page). */
std::filesystem::path pathFromUtf8 (std::string_view);

/** A whole file's bytes, or nothing with `error` set. Not for the audio thread. */
std::optional<std::vector<std::uint8_t>> readFile (const std::filesystem::path&, std::string& error);

/** The patch data inside a Surge XT .fxp file: the bytes after its 60-byte header ('CcnK',
    'FPCh', 'cjs3', chunk size at 56, big-endian). This is what Surge's own patch loader passes
    to its state loader, so it's also the plugin's state. */
std::optional<std::vector<std::uint8_t>> surgeFxpChunk (const std::vector<std::uint8_t>& file, std::string& error);

/** The test synth's preset format: lines of key=value; the only key is wave (sine or square).
    Blank lines and lines starting with # are ignored. */
enum class TestWave : int { sine = 0, square = 1 };
std::optional<TestWave> parseTestSynthPreset (std::string_view text, std::string& error);
}
