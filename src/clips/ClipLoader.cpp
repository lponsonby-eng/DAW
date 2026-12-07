#include "clips/ClipLoader.h"

#include <algorithm>

namespace livedaw
{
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
                result = decode (job.path, job.sampleRate);
            }
            catch (const std::exception& e)
            {
                result = { nullptr, std::string ("couldn't decode: ") + e.what() };
            }
            if (result.audio == nullptr && result.error.empty())
                result.error = "couldn't decode " + job.path.filename().string();
        }

        l.lock();
        done.push_back ({ job.generation, std::move (job.file), std::move (result) });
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
        jobs.push_back ({ generation, file, songFolder.empty() ? std::filesystem::path() : songFolder / std::filesystem::path (file), rate });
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

void ClipLoader::reloadAll()
{
    ++generation;
    {
        const std::lock_guard l (lock);
        jobs.clear();
    }
    std::vector<std::string> files;
    for (const auto& [file, e] : entries)
        files.push_back (file);
    entries.clear();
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
        ++generation;
        const std::lock_guard l (lock);
        jobs.clear();
    }

    for (auto it = entries.begin(); it != entries.end();)
    {
        if (std::find (files.begin(), files.end(), it->first) == files.end())
        {
            it = entries.erase (it);
            removed = true;
        }
        else
        {
            ++it;
        }
    }
    for (const auto& f : files)
        if (entries.count (f) == 0)
        {
            if (rate > 0.0)
                request (f);
            else
                entries[f].status.state = State::loading;
        }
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
        if (d.generation != generation)
            continue;  // loaded for an older folder or rate
        const auto it = entries.find (d.file);
        if (it == entries.end() || it->second.status.state != State::loading)
            continue;  // no longer wanted
        auto& e = it->second;
        if (d.result.audio != nullptr)
        {
            e.audio = std::move (d.result.audio);
            e.status = { State::ready, {}, e.audio->bytes() };
        }
        else
        {
            e.status = { State::failed, std::move (d.result.error), 0 };
        }
        changed = true;
    }
    if (changed)
        rebuildBank();
    return bankDirty();
}

void ClipLoader::rebuildBank()
{
    auto b = std::make_shared<ClipBank>();
    b->sampleRate = rate;
    for (const auto& [file, e] : entries)
        if (e.audio != nullptr)
            b->entries.emplace_back (clipFileHash (file), e.audio);
    if (b->entries != currentBank->entries || b->sampleRate != currentBank->sampleRate)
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
