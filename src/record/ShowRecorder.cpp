#include "record/ShowRecorder.h"

#include <array>
#include <chrono>
#include <cmath>
#include <system_error>
#include <vector>

namespace livedaw::record
{
namespace
{
constexpr int headerBytes = 44;

void put16 (char* p, std::uint16_t v)
{
    p[0] = static_cast<char> (v & 0xFF);
    p[1] = static_cast<char> (v >> 8);
}
void put32 (char* p, std::uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        p[i] = static_cast<char> ((v >> (8 * i)) & 0xFF);
}

std::array<char, headerBytes> wavHeader (double sampleRate, std::uint64_t dataBytes)
{
    std::array<char, headerBytes> h {};
    const auto rate = static_cast<std::uint32_t> (std::lround (sampleRate));
    const auto data = static_cast<std::uint32_t> (dataBytes);
    std::copy_n ("RIFF", 4, h.data());
    put32 (h.data() + 4, 36u + data);
    std::copy_n ("WAVE", 4, h.data() + 8);
    std::copy_n ("fmt ", 4, h.data() + 12);
    put32 (h.data() + 16, 16);
    put16 (h.data() + 20, 1);   // PCM
    put16 (h.data() + 22, 2);   // stereo
    put32 (h.data() + 24, rate);
    put32 (h.data() + 28, rate * 6);
    put16 (h.data() + 32, 6);   // block align: 2 channels x 3 bytes
    put16 (h.data() + 34, 24);
    std::copy_n ("data", 4, h.data() + 36);
    put32 (h.data() + 40, data);
    return h;
}
}

std::filesystem::path partFile (const std::filesystem::path& first, int part)
{
    if (part <= 1)
        return first;
    auto name = first.stem().string() + " part " + std::to_string (part) + first.extension().string();
    return first.parent_path() / name;
}

ShowRecorder::ShowRecorder (std::size_t ringFrames) : recordRing (ringFrames) {}

ShowRecorder::~ShowRecorder() { stop(); }

std::string ShowRecorder::start (const std::filesystem::path& file, double sampleRate)
{
    stop();
    if (sampleRate <= 0.0)
        return "There's no audio device running, so there's nothing to record.";
    std::error_code ec;
    if (! file.parent_path().empty())
        std::filesystem::create_directories (file.parent_path(), ec);
    {
        const std::lock_guard lock (statusLock);
        current = {};
        current.file = file;
        current.sampleRate = sampleRate;
    }
    firstFile = file;
    part = 1;
    if (! openPart (file))
    {
        const std::lock_guard lock (statusLock);
        return current.error;
    }
    recordRing.discard();
    droppedAtStart = recordRing.dropped();
    stopRequested.store (false);
    running.store (true);
    {
        const std::lock_guard lock (statusLock);
        current.recording = true;
    }
    writer = std::thread ([this] { run(); });
    recordRing.arm (true);
    return {};
}

void ShowRecorder::stop()
{
    recordRing.arm (false);
    stopRequested.store (true);
    if (writer.joinable())
        writer.join();
    running.store (false);
    const std::lock_guard lock (statusLock);
    current.recording = false;
}

ShowRecorder::Status ShowRecorder::status() const
{
    const std::lock_guard lock (statusLock);
    auto s = current;
    s.dropped = recordRing.dropped() - droppedAtStart;
    return s;
}

bool ShowRecorder::openPart (const std::filesystem::path& file)
{
    out.close();
    out.clear();
    out.open (file, std::ios::binary | std::ios::trunc);
    partDataBytes = 0;
    if (! out)
    {
        fail ("Couldn't create " + file.string() + ". Choose another recordings folder.");
        return false;
    }
    double rate;
    {
        const std::lock_guard lock (statusLock);
        current.file = file;
        rate = current.sampleRate;
    }
    const auto h = wavHeader (rate, 0);
    out.write (h.data(), headerBytes);
    out.flush();
    if (! out)
    {
        fail ("Couldn't write to " + file.string() + ".");
        return false;
    }
    return true;
}

bool ShowRecorder::writeFrames (const float* interleaved, std::size_t frames)
{
    static thread_local std::vector<char> bytes;
    bytes.resize (frames * 6);
    for (std::size_t i = 0; i < frames * 2; ++i)
    {
        const float v = std::isfinite (interleaved[i]) ? std::clamp (interleaved[i], -1.0f, 1.0f) : 0.0f;
        const auto s = static_cast<std::int32_t> (std::lround (static_cast<double> (v) * 8388607.0));
        bytes[3 * i] = static_cast<char> (s & 0xFF);
        bytes[3 * i + 1] = static_cast<char> ((s >> 8) & 0xFF);
        bytes[3 * i + 2] = static_cast<char> ((s >> 16) & 0xFF);
    }
    std::size_t done = 0;
    while (done < frames)
    {
        if (partDataBytes + 6 > maxDataBytes)
        {
            // The WAV size fields are 32-bit: carry on in the next part.
            if (! updateHeader())
                return false;
            if (! openPart (partFile (firstFile, ++part)))
                return false;
        }
        const auto room = static_cast<std::size_t> ((maxDataBytes - partDataBytes) / 6);
        const auto chunk = std::min (frames - done, std::max<std::size_t> (room, 1));
        out.write (bytes.data() + done * 6, static_cast<std::streamsize> (chunk * 6));
        if (! out)
        {
            fail ("Couldn't write the recording (is the disk full?). It stopped; what was recorded is kept.");
            return false;
        }
        partDataBytes += chunk * 6;
        done += chunk;
    }
    const std::lock_guard lock (statusLock);
    current.frames += frames;
    current.bytes += frames * 6;
    return true;
}

bool ShowRecorder::updateHeader()
{
    double rate;
    {
        const std::lock_guard lock (statusLock);
        rate = current.sampleRate;
    }
    const auto h = wavHeader (rate, partDataBytes);
    const auto end = out.tellp();
    out.seekp (0);
    out.write (h.data(), headerBytes);
    out.seekp (end);
    out.flush();
    if (! out)
    {
        fail ("Couldn't write the recording (is the disk full?). It stopped; what was recorded is kept.");
        return false;
    }
    return true;
}

void ShowRecorder::closePart()
{
    if (out.is_open())
    {
        updateHeader();
        out.close();
    }
}

void ShowRecorder::fail (std::string why)
{
    recordRing.arm (false);
    const std::lock_guard lock (statusLock);
    if (! current.error.empty())
        return;  // keep the first reason
    current.error = std::move (why);
    current.recording = false;
}

void ShowRecorder::run()
{
    std::vector<float> chunk (8192 * 2);
    auto lastHeader = std::chrono::steady_clock::now();
    bool ok = true;
    for (;;)
    {
        const bool stopping = stopRequested.load();
        std::size_t n;
        while (ok && (n = recordRing.pop (chunk.data(), 8192)) > 0)
            ok = writeFrames (chunk.data(), n);
        if (! ok)
            break;
        const auto now = std::chrono::steady_clock::now();
        if (now - lastHeader >= std::chrono::milliseconds (headerIntervalMs))
        {
            lastHeader = now;
            if (! updateHeader())
                break;
        }
        if (stopping)
            break;  // drained after the stop was asked for: nothing more will come
        std::this_thread::sleep_for (std::chrono::milliseconds (20));
    }
    if (out.is_open())
    {
        if (ok)
            closePart();
        else
        {
            out.clear();
            updateHeader();  // in place: often still possible on a full disk; if not, the last update stands
            out.close();
        }
    }
    const std::lock_guard lock (statusLock);
    current.recording = false;
}
}
