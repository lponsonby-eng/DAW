#pragma once

#include <cmath>
#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

namespace livedaw
{
/** One audio file, decoded and resampled to the device rate. Immutable once built. */
struct DecodedAudio
{
    std::vector<float> left, right;  // right is empty for a mono file
    std::int64_t length() const noexcept { return static_cast<std::int64_t> (left.size()); }
    bool isStereo() const noexcept { return ! right.empty(); }
    std::size_t bytes() const noexcept { return (left.size() + right.size()) * sizeof (float); }
};

/** A clip file name's 64-bit FNV-1a hash: how the audio thread finds a clip's audio without
    comparing or copying strings. Never 0. */
inline std::uint64_t clipFileHash (std::string_view file) noexcept
{
    std::uint64_t h = 1469598103934665603ULL;
    for (char c : file)
        h = (h ^ static_cast<unsigned char> (c)) * 1099511628211ULL;
    return h == 0 ? 1 : h;
}

/** The hash of a file played at another speed or pitch (phase 21); the file's own when it isn't. */
inline std::uint64_t clipRenderHash (std::uint64_t fileHash, double speed, int semitones) noexcept
{
    if (speed == 1.0 && semitones == 0)
        return fileHash;
    std::uint64_t h = fileHash;
    for (auto v : { static_cast<std::uint64_t> (std::llround (speed * 1.0e8)), static_cast<std::uint64_t> (semitones + 1000) })
        h = (h ^ v) * 1099511628211ULL;
    return h == 0 ? 1 : h;
}

/** Decoded audio for a song's clips, at one sample rate. Built on the message thread (from the
    loader's results), handed to the audio thread as an immutable snapshot, and freed on the
    message thread. Shares audio with older banks, so a new bank costs no copying. */
struct ClipBank
{
    double sampleRate = 0.0;
    std::vector<std::pair<std::uint64_t, std::shared_ptr<const DecodedAudio>>> entries;  // by render hash (the file's hash when it plays as it is)
    /** The same audio by its file's hash: another tempo's version stands in while the right one renders. */
    std::vector<std::pair<std::uint64_t, std::shared_ptr<const DecodedAudio>>> byFile;

    /** Audio thread: this render of the file, or else any other. */
    const DecodedAudio* find (std::uint64_t renderHash, std::uint64_t fileHash) const noexcept
    {
        if (const auto* exact = find (renderHash))
            return exact;
        for (const auto& [h, audio] : byFile)
            if (h == fileHash)
                return audio.get();
        return nullptr;
    }

    /** Audio thread: no allocation. nullptr if the file isn't (yet) loaded. */
    const DecodedAudio* find (std::uint64_t fileHash) const noexcept
    {
        for (const auto& [h, audio] : entries)
            if (h == fileHash)
                return audio.get();
        return nullptr;
    }
};
}
