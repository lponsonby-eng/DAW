#include "clips/ClipLoader.h"

#include <algorithm>

#include "clips/TimeStretch.h"

#include <charconv>
#include <cmath>

namespace livedaw
{
namespace
{
struct Render
{
    std::string file;
    double speed = 1.0;
    int semitones = 0;
};

Render renderOf (const std::string& key)
{
    const auto line = key.find ('\n');
    if (line == std::string::npos)
        return { key };
    Render r { key.substr (0, line) };
    long long speed = 100000000;
    const char* end = key.data() + key.size();
    const auto a = std::from_chars (key.data() + line + 1, end, speed);
    if (a.ptr < end)
        std::from_chars (a.ptr + 1, end, r.semitones);
    r.speed = static_cast<double> (speed) / 1.0e8;
    return r;
}

std::string fileOf (const std::string& key) { return key.substr (0, key.find ('\n')); }
}

std::string clipRenderKey (const std::string& file, double speed, int semitones)
{
    if (speed == 1.0 && semitones == 0)
        return file;
    return file + "\n" + std::to_string (std::llround (speed * 1.0e8)) + "s" + std::to_string (semitones);
}

ClipLoader::ClipLoader (Decoder decoder) : decode (std::move (decoder)), currentBank (std::make_shared<const ClipBank>())
{
    worker = std::thread ([this] { run(); });
}

ClipLoader::~ClipLoader()
{
    {
        const std::lock_guard l (lock);
        quit = true;
        jobs.clear();
    }
    wake.notify_all();
    worker.join();
}

void ClipLoader::run()
{
    std::unique_lock l (lock);
    for (;;)
    {
        wake.wait (l, [this] { return quit || ! jobs.empty(); });
        if (quit)
            return;
        auto job = std::move (jobs.front());
        jobs.pop_front();
        ++busy;
        l.unlock();

        DecodeResult result;
        if (job.path.empty())
            result.error = "save the song first: clip files are found next to the song file";
        else if (std::error_code ec; ! std::filesystem::is_regular_file (job.path, ec))
            result.error = "file not found: " + job.path.string();
        else
        {
            try
            {
                const auto render = renderOf (job.file);
                result = decode (job.path, job.sampleRate);
                if (result.audio != nullptr && (render.speed != 1.0 || render.semitones != 0))
                    result = { stretchAudio (*result.audio, job.sampleRate, render.speed, render.semitones), {} };
            }
            catch (const std::exception& e)
            {
                result = { nullptr, std::string ("couldn't decode: ") + e.what() };
            }
            if (result.audio == nullptr && result.error.empty())
                result.error = "couldn't decode " + job.path.filename().string();
        }

        l.lock();
        done.push_back ({ job.generation, std::move (job.file), std::move (result), job.prefetch, std::move (job.prefetchId) });
        --busy;
        if (jobs.empty() && busy == 0)
            idle.notify_all();
    }
}

void ClipLoader::request (const std::string& file)
{
    auto& e = entries[file];
    e = {};
    e.status.state = State::loading;
    {
        const std::lock_guard l (lock);
        jobs.push_back ({ generation, file, songFolder.empty() ? std::filesystem::path() : songFolder / std::filesystem::path (fileOf (file)), rate });
    }
    wake.notify_one();
}

void ClipLoader::setSampleRate (double sampleRate)
{
    if (sampleRate == rate)
        return;
    rate = sampleRate;
    reloadAll();
}

std::filesystem::path ClipLoader::fullPath (const std::string& file) const
{
    return songFolder.empty() ? std::filesystem::path() : (songFolder / std::filesystem::path (file)).lexically_normal();
}

void ClipLoader::prefetch (const std::filesystem::path& folder, const std::vector<std::string>& files)
{
    std::vector<std::filesystem::path> paths;  // with the render, as fullPath() gives them: names, not files
    if (! folder.empty())
        for (const auto& f : files)
            paths.push_back ((folder / std::filesystem::path (f)).lexically_normal());
    // Drop what's no longer wanted, unless the current song is waiting on it.
    for (auto it = prefetched.begin(); it != prefetched.end();)
    {
        const bool adopted = std::any_of (entries.begin(), entries.end(), [&] (const auto& kv) {
            return kv.second.status.state == State::loading && fullPath (kv.first) == it->first;
        });
        if (std::find (paths.begin(), paths.end(), it->first) == paths.end() && ! adopted)
            it = prefetched.erase (it);
        else
            ++it;
    }
    for (std::size_t i = 0; i < paths.size(); ++i)
    {
        const auto& p = paths[i];
        if (prefetched.count (p) != 0)
            continue;
        prefetched[p].status.state = State::loading;
        if (rate > 0.0)
        {
            {
                const std::lock_guard l (lock);
                jobs.push_back ({ prefetchGeneration, files[i], (folder / std::filesystem::path (fileOf (files[i]))).lexically_normal(), rate, true, p });
            }
            wake.notify_one();
        }
    }
}

int ClipLoader::prefetchedReady() const
{
    return static_cast<int> (std::count_if (prefetched.begin(), prefetched.end(), [] (const auto& kv) { return kv.second.status.state == State::ready; }));
}

int ClipLoader::prefetchedLoading() const
{
    return static_cast<int> (std::count_if (prefetched.begin(), prefetched.end(), [] (const auto& kv) { return kv.second.status.state == State::loading; }));
}

void ClipLoader::reloadAll()
{
    ++generation;
    ++prefetchGeneration;
    {
        const std::lock_guard l (lock);
        jobs.clear();
    }
    prefetched.clear();  // the next prefetch() asks for them again
    std::vector<std::string> files;
    for (const auto& [file, e] : entries)
        files.push_back (file);
    entries.clear();
    retired.clear();
    rebuildBank();
    if (rate > 0.0)
        for (const auto& f : files)
            request (f);
    else
        for (const auto& f : files)
            entries[f].status.state = State::loading;  // waits for a sample rate
}

void ClipLoader::want (const std::filesystem::path& folder, const std::vector<std::string>& files)
{
    bool removed = false;
    if (folder != songFolder)
    {
        songFolder = folder;
        removed = ! entries.empty();
        entries.clear();
        retired.clear();
        ++generation;
        const std::lock_guard l (lock);
        std::erase_if (jobs, [] (const Job& j) { return ! j.prefetch; });  // prefetches still count
    }

    for (auto it = entries.begin(); it != entries.end();)
    {
        if (std::find (files.begin(), files.end(), it->first) == files.end())
        {
            if (it->second.status.state == State::ready)
                retired[fileOf (it->first)] = it->second;  // dropped below unless another version is on its way
            it = entries.erase (it);
            removed = true;
        }
        else
        {
            ++it;
        }
    }
    {
        // A tempo slider asks for many versions: only the last is worth making.
        const std::lock_guard l (lock);
        std::erase_if (jobs, [&files] (const Job& j) { return ! j.prefetch && std::find (files.begin(), files.end(), j.file) == files.end(); });
        if (jobs.empty() && busy == 0)
            idle.notify_all();
    }
    for (const auto& f : files)
        if (entries.count (f) == 0)
        {
            // Prefetched for this song (it was the setlist's next one): ready at once, or adopted
            // while it finishes.
            if (const auto it = songFolder.empty() ? prefetched.end() : prefetched.find (fullPath (f)); it != prefetched.end())
            {
                entries[f] = it->second;
                removed = removed || it->second.status.state != State::loading;  // (the bank gains it)
                continue;
            }
            if (rate > 0.0)
                request (f);
            else
                entries[f].status.state = State::loading;
        }
    dropRetired();
    if (removed)
        rebuildBank();  // drop audio no longer used, so it can be freed
}

bool ClipLoader::poll()
{
    std::vector<Done> finished;
    {
        const std::lock_guard l (lock);
        finished.swap (done);
    }
    bool changed = false;
    for (auto& d : finished)
    {
        if (d.prefetch)
        {
            if (d.generation != prefetchGeneration)
                continue;
            const auto it = prefetched.find (d.prefetchId);
            if (it == prefetched.end() || it->second.status.state != State::loading)
                continue;
            auto& e = it->second;
            if (d.result.audio != nullptr)
            {
                e.audio = std::move (d.result.audio);
                e.status = { State::ready, {}, e.audio->bytes(), static_cast<double> (e.audio->length()) / std::max (1.0, rate) };
            }
            else
                e.status = { State::failed, std::move (d.result.error), 0, 0.0 };
            // The current song may be waiting on it (it became current mid-prefetch).
            for (auto& [file, entry] : entries)
                if (entry.status.state == State::loading && fullPath (file) == d.prefetchId)
                {
                    entry = e;
                    changed = true;
                }
            continue;
        }
        if (d.generation != generation)
            continue;  // loaded for an older folder or rate
        const auto it = entries.find (d.file);
        if (it == entries.end() || it->second.status.state != State::loading)
            continue;  // no longer wanted
        auto& e = it->second;
        if (d.result.audio != nullptr)
        {
            e.audio = std::move (d.result.audio);
            e.status = { State::ready, {}, e.audio->bytes(), static_cast<double> (e.audio->length()) / std::max (1.0, rate) };
        }
        else
        {
            e.status = { State::failed, std::move (d.result.error), 0, 0.0 };
        }
        changed = true;
    }
    if (changed)
    {
        dropRetired();
        rebuildBank();
    }
    return bankDirty();
}

void ClipLoader::dropRetired()
{
    std::erase_if (retired, [this] (const auto& old) {
        return std::none_of (entries.begin(), entries.end(), [&old] (const auto& kv) { return kv.second.status.state == State::loading && fileOf (kv.first) == old.first; });
    });
}

void ClipLoader::rebuildBank()
{
    auto b = std::make_shared<ClipBank>();
    b->sampleRate = rate;
    for (const auto& [file, e] : entries)
        if (e.audio != nullptr)
        {
            const auto render = renderOf (file);
            b->entries.emplace_back (clipRenderHash (clipFileHash (render.file), render.speed, render.semitones), e.audio);
            b->byFile.emplace_back (clipFileHash (render.file), e.audio);
        }
    for (const auto& [file, e] : retired)
        b->byFile.emplace_back (clipFileHash (file), e.audio);
    if (b->entries != currentBank->entries || b->byFile != currentBank->byFile || b->sampleRate != currentBank->sampleRate)
    {
        currentBank = std::move (b);
        dirty = true;
    }
}

bool ClipLoader::bankDirty()
{
    const bool d = dirty;
    dirty = false;
    return d;
}

std::optional<ClipLoader::FileStatus> ClipLoader::status (const std::string& file) const
{
    const auto it = entries.find (file);
    if (it == entries.end())
        return std::nullopt;
    return it->second.status;
}

std::size_t ClipLoader::totalBytes() const
{
    std::size_t total = 0;
    for (const auto& [file, e] : entries)
        total += e.status.bytes;
    return total;
}

int ClipLoader::loadingCount() const
{
    return static_cast<int> (std::count_if (entries.begin(), entries.end(), [] (const auto& kv) { return kv.second.status.state == State::loading; }));
}

bool ClipLoader::waitUntilIdle (std::chrono::milliseconds timeout)
{
    std::unique_lock l (lock);
    const bool ok = idle.wait_for (l, timeout, [this] { return jobs.empty() && busy == 0; });
    return ok;
}
}
