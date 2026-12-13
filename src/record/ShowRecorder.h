#pragma once

#include "record/RecordRing.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>

namespace livedaw::record
{
/**
 * Records the show to disk (docs/phase17b-cue-and-recording.md): drains the ring on its own thread
 * into a 24-bit stereo WAV file. The header is brought up to date every couple of seconds, so a
 * crash leaves a playable file. A file close to the WAV size limit (4 GB, about 4 hours at 48 kHz)
 * continues in a new file named "... part 2". A write error stops the recording and is reported;
 * the audio thread never notices. Pure C++: no JUCE.
 */
class ShowRecorder
{
public:
    explicit ShowRecorder (std::size_t ringFrames = std::size_t { 1 } << 20);
    ~ShowRecorder();

    /** What the engine pushes into. */
    RecordRing& ring() noexcept { return recordRing; }

    /** Starts recording to file (its folder is made if needed). Returns "" or what went wrong. */
    std::string start (const std::filesystem::path& file, double sampleRate);
    /** Writes what's left and closes the file. */
    void stop();

    struct Status
    {
        bool recording = false;
        std::filesystem::path file;  // the file being written (or the last one)
        double sampleRate = 0.0;
        std::uint64_t frames = 0;    // written in this recording, across parts
        std::uint64_t bytes = 0;
        std::uint64_t dropped = 0;   // frames the audio thread couldn't hand over
        std::string error;           // why the last recording stopped by itself
    };
    Status status() const;

    /** For tests: the most data bytes in one file before continuing in the next part. */
    void setMaxDataBytes (std::uint64_t bytes) noexcept { maxDataBytes = bytes; }
    /** For tests: how often the header is brought up to date. */
    void setHeaderIntervalMs (int ms) noexcept { headerIntervalMs = ms; }

private:
    void run();
    bool openPart (const std::filesystem::path&);
    bool writeFrames (const float* interleaved, std::size_t frames);
    bool updateHeader();
    void closePart();
    void fail (std::string);

    RecordRing recordRing;
    std::thread writer;
    std::atomic<bool> stopRequested { false };
    std::atomic<bool> running { false };

    // Writer thread (and start/stop while it isn't running).
    std::ofstream out;
    std::uint64_t partDataBytes = 0;
    int part = 1;
    std::filesystem::path firstFile;
    std::uint64_t maxDataBytes = 0xFFFFFFFFull - 64 * 1024 * 1024;
    int headerIntervalMs = 2000;

    mutable std::mutex statusLock;
    Status current;
    std::uint64_t droppedAtStart = 0;
};

/** "<stem> part N.wav" next to the first file. */
std::filesystem::path partFile (const std::filesystem::path& first, int part);
}
