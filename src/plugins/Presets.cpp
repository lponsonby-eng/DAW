#include "plugins/Presets.h"

#include <algorithm>
#include <fstream>
#include <iterator>

namespace livedaw::presets
{
std::filesystem::path pathFromUtf8 (std::string_view text)
{
    const std::u8string utf8 (text.begin(), text.end());
    return std::filesystem::path (utf8);
}

namespace
{
    std::string utf8 (const std::filesystem::path& p)
    {
        const auto u = p.u8string();  // .string() can throw on Windows for names outside the code page
        return std::string (u.begin(), u.end());
    }
}

std::optional<std::vector<std::uint8_t>> readFile (const std::filesystem::path& path, std::string& error)
{
    std::ifstream in (path, std::ios::binary);
    if (! in)
    {
        error = "Can't open " + utf8 (path);
        return std::nullopt;
    }
    std::vector<std::uint8_t> bytes ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
    if (in.bad())
    {
        error = "Can't read " + utf8 (path);
        return std::nullopt;
    }
    return bytes;
}

namespace
{
    std::uint32_t bigEndian (const std::vector<std::uint8_t>& b, std::size_t at)
    {
        return (std::uint32_t (b[at]) << 24) | (std::uint32_t (b[at + 1]) << 16) | (std::uint32_t (b[at + 2]) << 8) | std::uint32_t (b[at + 3]);
    }
    bool tagAt (const std::vector<std::uint8_t>& b, std::size_t at, std::string_view tag)
    {
        return std::equal (tag.begin(), tag.end(), b.begin() + static_cast<std::ptrdiff_t> (at));
    }
}

std::optional<std::vector<std::uint8_t>> surgeFxpChunk (const std::vector<std::uint8_t>& file, std::string& error)
{
    constexpr std::size_t header = 60;
    if (file.size() < header || ! tagAt (file, 0, "CcnK") || ! tagAt (file, 8, "FPCh"))
    {
        error = "This isn't an .fxp patch file.";
        return std::nullopt;
    }
    if (! tagAt (file, 16, "cjs3"))
    {
        error = "This .fxp patch isn't for Surge XT.";
        return std::nullopt;
    }
    const auto size = bigEndian (file, 56);
    if (size == 0 || size > file.size() - header)
    {
        error = "This .fxp patch is cut short.";
        return std::nullopt;
    }
    return std::vector<std::uint8_t> (file.begin() + header, file.begin() + static_cast<std::ptrdiff_t> (header + size));
}

std::optional<TestWave> parseTestSynthPreset (std::string_view text, std::string& error)
{
    TestWave wave = TestWave::sine;
    int lineNumber = 0;
    while (! text.empty())
    {
        const auto end = text.find ('\n');
        auto line = text.substr (0, end);
        text = end == std::string_view::npos ? std::string_view() : text.substr (end + 1);
        ++lineNumber;
        while (! line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
            line.remove_suffix (1);
        while (! line.empty() && (line.front() == ' ' || line.front() == '\t'))
            line.remove_prefix (1);
        if (line.empty() || line.front() == '#')
            continue;
        const auto where = "line " + std::to_string (lineNumber) + ": ";
        const auto eq = line.find ('=');
        if (eq == std::string_view::npos)
        {
            error = where + "expected key=value";
            return std::nullopt;
        }
        const auto key = line.substr (0, eq), value = line.substr (eq + 1);
        if (key != "wave")
        {
            error = where + "unknown key \"" + std::string (key) + "\" (known: wave)";
            return std::nullopt;
        }
        if (value == "sine")
            wave = TestWave::sine;
        else if (value == "square")
            wave = TestWave::square;
        else
        {
            error = where + "wave must be sine or square";
            return std::nullopt;
        }
    }
    return wave;
}

namespace
{
    constexpr std::string_view soundMagic = "livedaw-sound 1\n";
}

std::vector<std::uint8_t> wrapSound (std::string_view soundId, const std::vector<std::uint8_t>& bytes)
{
    std::vector<std::uint8_t> out (soundMagic.begin(), soundMagic.end());
    out.insert (out.end(), soundId.begin(), soundId.end());
    out.push_back ('\n');
    out.insert (out.end(), bytes.begin(), bytes.end());
    return out;
}

bool isSoundFile (const std::vector<std::uint8_t>& file)
{
    return file.size() >= soundMagic.size() && std::equal (soundMagic.begin(), soundMagic.end(), file.begin());
}

std::optional<std::vector<std::uint8_t>> unwrapSound (const std::vector<std::uint8_t>& file, std::string_view soundId, std::string& error)
{
    const auto start = file.begin() + static_cast<std::ptrdiff_t> (std::min (soundMagic.size(), file.size()));
    const auto line = std::find (start, file.end(), static_cast<std::uint8_t> ('\n'));
    if (! isSoundFile (file) || line == file.end())
    {
        error = "This isn't a sound saved by Live DAW, or it's damaged.";
        return std::nullopt;
    }
    if (const std::string madeWith (start, line); madeWith != soundId)
    {
        error = "This sound was made with " + madeWith + ", but " + std::string (soundId) + " is loaded.";
        return std::nullopt;
    }
    return std::vector<std::uint8_t> (line + 1, file.end());
}

bool writeFile (const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes, std::string& error)
{
    std::error_code failed;
    std::filesystem::create_directories (path.parent_path(), failed);
    auto temporary = path;
    temporary += ".part";
    {
        std::ofstream out (temporary, std::ios::binary | std::ios::trunc);
        out.write (reinterpret_cast<const char*> (bytes.data()), static_cast<std::streamsize> (bytes.size()));
        out.flush();
        if (! out)
        {
            error = "Can't write " + utf8 (path);
            return false;
        }
    }
    std::filesystem::rename (temporary, path, failed);
    if (failed)
    {
        error = "Can't write " + utf8 (path) + ": " + failed.message();
        std::filesystem::remove (temporary, failed);
        return false;
    }
    return true;
}
}
