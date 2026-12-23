#pragma once

#include "engine/ClipBank.h"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace livedaw
{
/** What a decoder returns: audio at the requested rate, or why it couldn't. */
struct DecodeResult
{
    std::shared_ptr<const DecodedAudio> audio;
    std::string error;
};

/** How a clip's file is asked for at another speed or pitch (phase 21): "file\nspeed*1e8/semitones".
    Just the file when it plays as it is. */
std::string clipRenderKey (const std::string& file, double speed, int semitones);

/** Decodes one file and resamples it to sampleRate. Runs on the loader thread. */
using Decoder = std::function<DecodeResult (const std::filesystem::path& file, double sampleRate)>;

/**
 * Loads the audio files a song's clips use, on its own background thread, and
 * builds the ClipBank the engine plays from.
 *
 * Message thread: tell it what the song needs with want(), and call poll()
 * regularly (from a timer); when poll() returns true, publish bank() to the
 * engine. Files stay cached while a song uses them, so an edit that keeps a
 * file never reloads it. Files can be asked for stretched or transposed (clipRenderKey): after a
 * tempo change the version playing stays in the bank until the new one is ready. Changing the sample rate or the song's folder, or
 * reloadAll(), loads everything again.
 *
 * The loader thread only decodes; all bookkeeping is on the message thread.
 */
class ClipLoader
{
public:
    explicit ClipLoader (Decoder decoder);
    ~ClipLoader();

    ClipLoader (const ClipLoader&) = delete;
    ClipLoader& operator= (const ClipLoader&) = delete;

    void setSampleRate (double sampleRate);

    /** The files (relative to folder) the song uses now. An empty folder means the song isn't
        saved yet: its files can't be found, and are reported as such. */
    void want (const std::filesystem::path& folder, const std::vector<std::string>& files);

    /** Files another song will use soon (the setlist's next song, docs/phase17a-setlist.md):
        decoded in the background, after the current song's, and kept aside. When want() later
        asks for one of them (same full path), it's ready at once. Each call replaces the last
        one's list; an empty list frees them. */
    void prefetch (const std::filesystem::path& folder, const std::vector<std::string>& files);
    /** For tests and the status panel: prefetched files ready, and still loading. */
    int prefetchedReady() const;
    int prefetchedLoading() const;

    /** Forgets every loaded file and loads them again (after editing them elsewhere, say). */
    void reloadAll();

    /** Takes in finished loads. True if bank() changed since the last poll() that said so. */
    bool poll();

    std::shared_ptr<const ClipBank> bank() const { return currentBank; }

    enum class State { loading, ready, failed };
    struct FileStatus
    {
        State state = State::loading;
        std::string error;
        std::size_t bytes = 0;
        double seconds = 0.0;  // how long it plays, once ready
    };
    /** nullopt if the file isn't wanted. */
    std::optional<FileStatus> status (const std::string& file) const;
    std::size_t totalBytes() const;
    int loadingCount() const;

    /** For tests: blocks until nothing is waiting or being decoded. Call poll() after. */
    bool waitUntilIdle (std::chrono::milliseconds timeout);

private:
    struct Job
    {
        std::uint64_t generation;
        std::string file;
        std::filesystem::path path;
        double sampleRate;
        bool prefetch = false;
        std::filesystem::path prefetchId = {};  // prefetched's key
    };
    struct Done
    {
        std::uint64_t generation;
        std::string file;
        DecodeResult result;
        bool prefetch = false;
        std::filesystem::path prefetchId;
    };
    struct Entry
    {
        FileStatus status;
        std::shared_ptr<const DecodedAudio> audio;
    };

    void run();
    void request (const std::string& file);
    void rebuildBank();
    bool bankDirty();

    Decoder decode;

    // Message thread only.
    double rate = 0.0;
    std::filesystem::path songFolder;
    std::map<std::string, Entry> entries;  // wanted files
    std::map<std::string, Entry> retired;  // by file: the last version ready, until the wanted one is
    void dropRetired();
    std::shared_ptr<const ClipBank> currentBank;
    bool dirty = false;                    // bank() changed since poll() last said so
    std::uint64_t generation = 1;          // bumped whenever earlier loads stop counting
    std::map<std::filesystem::path, Entry> prefetched;  // by full path
    std::uint64_t prefetchGeneration = 1;  // bumped when earlier prefetches stop counting (a new rate)
    std::filesystem::path fullPath (const std::string& file) const;

    // Shared with the loader thread.
    mutable std::mutex lock;
    std::condition_variable wake, idle;
    std::deque<Job> jobs;
    std::vector<Done> done;
    int busy = 0;
    bool quit = false;
    std::thread worker;
};
}
