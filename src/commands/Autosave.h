#pragma once

#include "commands/Song.h"

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace livedaw::commands
{
/** Autosave and crash recovery (phase 11). Message thread only, except the writer thread inside.

    - autosave.json holds the song with unsaved changes and the file it came from. It is written
      2 s after the last change, on a background thread, atomically (temporary file, then rename).
      It is removed once nothing is unsaved (after a Save, or undoing back to the saved song).
    - "running" is a marker present while the app runs. If it's still there at the next start,
      the app didn't close properly.

    Never touches the user's own song file. */
class Autosave
{
public:
    static constexpr double delayMs = 2000.0;

    explicit Autosave (std::filesystem::path folder);
    ~Autosave();  // finishes any write in progress; leaves the files (see quitCleanly)

    struct Recovery
    {
        Song song;
        std::string sourceFile;  // "" for a song never saved
        bool crashed = false;    // the app didn't close properly (otherwise: it quit with unsaved changes)
        std::string savedAt;     // local time of the autosave, "21:14"
    };
    /** Call once at start: what can be recovered, if anything. Then marks the app as running. */
    std::optional<Recovery> start();

    /** Call often (e.g. every timer tick) with the store's version and whether the song has
        unsaved changes; writes when due. */
    void tick (double nowMs, std::uint64_t version, bool dirty, const Song&, const std::string& sourceFile);

    /** Drops the autosave (e.g. the user chose Discard, or opened another song). */
    void discard();
    /** A clean quit: removes the running marker. An autosave of unsaved changes stays, so they
        are offered again at the next start. */
    void quitCleanly();

    /** Waits for the writer (tests). */
    void flush();
    std::filesystem::path file() const { return folder / "autosave.json"; }
    std::filesystem::path marker() const { return folder / "running"; }
    int writes() const;  // finished writes (tests, status)
    std::string lastError() const;

private:
    void post (std::optional<std::string> text);  // nullopt removes the file
    void writerLoop();

    std::filesystem::path folder;
    std::uint64_t lastVersion = 0;
    double lastChangeAt = 0.0;
    bool haveVersion = false;
    std::optional<std::uint64_t> writtenVersion;  // what autosave.json holds; nullopt: no file
    bool fileExists = false;

    mutable std::mutex mutex;
    std::condition_variable wake, idle;
    bool pending = false, busy = false, stopping = false;
    std::optional<std::string> pendingText;
    int writeCount = 0;
    std::string error;
    std::thread writer;
};

/** The autosave file's text, and reading it back (exposed for tests). */
std::string autosaveToJson (const Song&, const std::string& sourceFile, const std::string& savedAt);
std::optional<Autosave::Recovery> autosaveFromJson (const std::string& text);
}
