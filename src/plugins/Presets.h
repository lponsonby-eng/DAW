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

/** A sound edited in a plugin's own window and saved with the song: a header naming the plugin it
    was made with (Renderer::soundId), then the bytes the plugin gave. */
std::vector<std::uint8_t> wrapSound (std::string_view soundId, const std::vector<std::uint8_t>& bytes);
bool isSoundFile (const std::vector<std::uint8_t>& file);
/** The plugin's bytes, or nothing with `error` set if the file is for another plugin or damaged. */
std::optional<std::vector<std::uint8_t>> unwrapSound (const std::vector<std::uint8_t>& file, std::string_view soundId, std::string& error);
/** Writes beside the file, then moves it into place. */
bool writeFile (const std::filesystem::path&, const std::vector<std::uint8_t>&, std::string& error);

/** The test synth's preset format: lines of key=value; the only key is wave (sine or square).
    Blank lines and lines starting with # are ignored. */
enum class TestWave : int { sine = 0, square = 1 };
std::optional<TestWave> parseTestSynthPreset (std::string_view text, std::string& error);
}
