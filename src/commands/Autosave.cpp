#include "commands/Autosave.h"

#include "commands/SongFile.h"
#include "common/JsonFile.h"

#include <ctime>
#include <system_error>

namespace livedaw::commands
{
namespace
{
constexpr std::string_view autosaveFormat = "livedaw-autosave";

std::string localTimeNow()
{
    const std::time_t t = std::time (nullptr);
    std::tm tm {};
#if defined(_WIN32)
    localtime_s (&tm, &t);
#else
    localtime_r (&t, &tm);
#endif
    char text[8];
    std::strftime (text, sizeof text, "%H:%M", &tm);
    return text;
}
}

std::string autosaveToJson (const Song& song, const std::string& sourceFile, const std::string& savedAt)
{
    json::Json j;
    j["format"] = autosaveFormat;
    j["source"] = sourceFile;
    j["savedAt"] = savedAt;
    j["song"] = json::Json::parse (songToJson (song));
    return json::print (j);
}

std::optional<Autosave::Recovery> autosaveFromJson (const std::string& text)
{
    const auto j = json::Json::parse (text, nullptr, false);
    if (! j.is_object() || j.value ("format", "") != autosaveFormat || ! j.contains ("song"))
        return std::nullopt;
    auto loaded = songFromJson (json::print (j["song"]));
    if (! loaded.song)
        return std::nullopt;
    Autosave::Recovery r;
    r.song = std::move (*loaded.song);
    r.sourceFile = j.value ("source", "");
    r.savedAt = j.value ("savedAt", "");
    return r;
}

Autosave::Autosave (std::filesystem::path f) : folder (std::move (f))
{
    writer = std::thread ([this] { writerLoop(); });
}

Autosave::~Autosave()
{
    {
        std::lock_guard lock (mutex);
        stopping = true;
    }
    wake.notify_all();
    writer.join();
}

std::optional<Autosave::Recovery> Autosave::start()
{
    std::error_code ec;
    std::filesystem::create_directories (folder, ec);
    const bool crashed = std::filesystem::exists (marker(), ec);
    std::optional<Recovery> recovery;
    if (const auto text = json::readTextFile (file()))
    {
        recovery = autosaveFromJson (*text);
        if (recovery)
            recovery->crashed = crashed;
    }
    fileExists = std::filesystem::exists (file(), ec);
    json::writeTextFileAtomically (marker(), "Live DAW is running. If this file is here when it starts, it didn't close properly.\n");
    return recovery;
}

void Autosave::tick (double nowMs, std::uint64_t version, bool dirty, const Song& song, const std::string& sourceFile)
{
    if (! haveVersion || version != lastVersion)
    {
        haveVersion = true;
        lastVersion = version;
        lastChangeAt = nowMs;
    }
    if (! dirty)
    {
        // Nothing unsaved: no autosave either.
        if (fileExists)
            discard();
        return;
    }
    if (writtenVersion == version || nowMs - lastChangeAt < delayMs)
        return;
    writtenVersion = version;
    fileExists = true;
    post (autosaveToJson (song, sourceFile, localTimeNow()));
}

void Autosave::discard()
{
    writtenVersion.reset();
    fileExists = false;
    post (std::nullopt);
}

void Autosave::quitCleanly()
{
    flush();
    std::error_code ec;
    std::filesystem::remove (marker(), ec);
}

void Autosave::post (std::optional<std::string> text)
{
    {
        std::lock_guard lock (mutex);
        pending = true;
        pendingText = std::move (text);  // only the newest matters
    }
    wake.notify_all();
}

void Autosave::flush()
{
    std::unique_lock lock (mutex);
    idle.wait (lock, [this] { return ! pending && ! busy; });
}

int Autosave::writes() const
{
    std::lock_guard lock (mutex);
    return writeCount;
}

std::string Autosave::lastError() const
{
    std::lock_guard lock (mutex);
    return error;
}

void Autosave::writerLoop()
{
    std::unique_lock lock (mutex);
    for (;;)
    {
        wake.wait (lock, [this] { return pending || stopping; });
        if (! pending)
            return;  // stopping, nothing left to write
        auto text = std::move (pendingText);
        pending = false;
        busy = true;
        lock.unlock();

        std::string result;
        if (text)
            result = json::writeTextFileAtomically (file(), *text);
        else
        {
            std::error_code ec;
            std::filesystem::remove (file(), ec);
        }

        lock.lock();
        busy = false;
        error = result;
        if (text && result.empty())
            ++writeCount;
        idle.notify_all();
    }
}
}
