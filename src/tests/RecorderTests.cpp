#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "record/RecordRing.h"
#include "record/ShowRecorder.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <thread>
#include <vector>

using namespace livedaw::record;

namespace
{
struct Wav
{
    bool ok = false;
    std::uint32_t riffSize = 0, rate = 0, dataBytes = 0;
    std::uint16_t format = 0, channels = 0, bits = 0;
    std::vector<std::int32_t> samples;  // interleaved, as stored
    std::uintmax_t fileBytes = 0;
};

std::uint32_t le (const unsigned char* p, int n)
{
    std::uint32_t v = 0;
    for (int i = 0; i < n; ++i)
        v |= static_cast<std::uint32_t> (p[i]) << (8 * i);
    return v;
}

Wav readWav (const std::filesystem::path& file)
{
    Wav w;
    std::ifstream in (file, std::ios::binary);
    std::vector<unsigned char> b ((std::istreambuf_iterator<char> (in)), std::istreambuf_iterator<char>());
    w.fileBytes = b.size();
    if (b.size() < 44 || std::string (b.begin(), b.begin() + 4) != "RIFF" || std::string (b.begin() + 8, b.begin() + 12) != "WAVE"
        || std::string (b.begin() + 36, b.begin() + 40) != "data")
        return w;
    w.riffSize = le (&b[4], 4);
    w.format = static_cast<std::uint16_t> (le (&b[20], 2));
    w.channels = static_cast<std::uint16_t> (le (&b[22], 2));
    w.rate = le (&b[24], 4);
    w.bits = static_cast<std::uint16_t> (le (&b[34], 2));
    w.dataBytes = le (&b[40], 4);
    for (std::size_t i = 44; i + 3 <= b.size() && i < 44 + w.dataBytes; i += 3)
    {
        auto v = static_cast<std::int32_t> (le (&b[i], 3));
        if (v & 0x800000)
            v -= 0x1000000;
        w.samples.push_back (v);
    }
    w.ok = true;
    return w;
}

std::filesystem::path tempFolder (const char* name)
{
    auto dir = std::filesystem::temp_directory_path() / ("livedaw-recorder-" + std::string (name));
    std::filesystem::remove_all (dir);
    return dir;
}

std::int32_t as24 (float v) { return static_cast<std::int32_t> (std::lround (static_cast<double> (std::clamp (v, -1.0f, 1.0f)) * 8388607.0)); }

void waitFor (auto condition)
{
    for (int i = 0; i < 400 && ! condition(); ++i)
        std::this_thread::sleep_for (std::chrono::milliseconds (5));
}
}

TEST_CASE ("the record ring hands blocks over in order and wraps around", "[recorder]")
{
    RecordRing ring (100);
    CHECK (ring.capacity() >= 100);
    std::vector<float> l (37), r (37), out (2 * 64);
    float next = 0.0f, expect = 0.0f;
    ring.push (l.data(), r.data(), 37);
    CHECK (ring.waiting() == 0);  // not armed: nothing is taken
    ring.arm (true);
    for (int round = 0; round < 50; ++round)
    {
        for (int i = 0; i < 37; ++i)
        {
            l[static_cast<std::size_t> (i)] = next;
            r[static_cast<std::size_t> (i)] = -next;
            next += 1.0f;
        }
        ring.push (l.data(), r.data(), 37);
        std::size_t n;
        while ((n = ring.pop (out.data(), 20)) > 0)
            for (std::size_t i = 0; i < n; ++i)
            {
                REQUIRE (out[2 * i] == expect);
                REQUIRE (out[2 * i + 1] == -expect);
                expect += 1.0f;
            }
    }
    CHECK (expect == next);
    CHECK (ring.dropped() == 0);
}

TEST_CASE ("a full record ring drops whole blocks and counts them", "[recorder]")
{
    RecordRing ring (63);
    REQUIRE (ring.capacity() == 63);
    ring.arm (true);
    std::vector<float> block (48, 0.25f);
    ring.push (block.data(), nullptr, 48);  // a mono device: right is left
    ring.push (block.data(), nullptr, 48);  // doesn't fit whole
    CHECK (ring.waiting() == 48);
    CHECK (ring.dropped() == 48);
    std::vector<float> out (2 * 64);
    CHECK (ring.pop (out.data(), 64) == 48);
    CHECK (out[1] == 0.25f);
    ring.push (block.data(), nullptr, 48);  // room again
    CHECK (ring.waiting() == 48);
    ring.discard();
    CHECK (ring.waiting() == 0);
}

TEST_CASE ("the show recorder writes a 24-bit stereo WAV of exactly what it was given", "[recorder]")
{
    const auto dir = tempFolder ("exact");
    const auto file = dir / "show.wav";
    ShowRecorder recorder (4096);
    REQUIRE (recorder.start (file, 48000.0).empty());
    CHECK (std::filesystem::exists (file));
    std::vector<float> l (128), r (128);
    std::vector<std::int32_t> expected;
    for (int block = 0; block < 300; ++block)
    {
        for (int i = 0; i < 128; ++i)
        {
            const double t = (block * 128 + i) / 48000.0;
            l[static_cast<std::size_t> (i)] = static_cast<float> (0.5 * std::sin (2 * 3.14159265 * 440 * t));
            r[static_cast<std::size_t> (i)] = block == 7 && i == 3 ? 1.7f : static_cast<float> (-0.25 * std::sin (2 * 3.14159265 * 220 * t));
            expected.push_back (as24 (l[static_cast<std::size_t> (i)]));
            expected.push_back (as24 (r[static_cast<std::size_t> (i)]));
        }
        while (recorder.ring().capacity() - recorder.ring().waiting() < 128)
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        recorder.ring().push (l.data(), r.data(), 128);
    }
    recorder.stop();
    const auto s = recorder.status();
    CHECK_FALSE (s.recording);
    CHECK (s.error.empty());
    CHECK (s.frames == 300 * 128);
    CHECK (s.dropped == 0);

    const auto w = readWav (file);
    REQUIRE (w.ok);
    CHECK (w.format == 1);
    CHECK (w.channels == 2);
    CHECK (w.bits == 24);
    CHECK (w.rate == 48000);
    CHECK (w.dataBytes == 300 * 128 * 6);
    CHECK (w.riffSize == 36 + w.dataBytes);
    CHECK (w.fileBytes == 44 + w.dataBytes);
    REQUIRE (w.samples.size() == expected.size());
    CHECK (w.samples == expected);  // including a sample over full scale, clamped
    std::filesystem::remove_all (dir);
}

TEST_CASE ("a recording in progress is a playable file: the header keeps up", "[recorder]")
{
    const auto dir = tempFolder ("progress");
    const auto file = dir / "show.wav";
    ShowRecorder recorder (4096);
    recorder.setHeaderIntervalMs (30);
    REQUIRE (recorder.start (file, 44100.0).empty());
    std::vector<float> block (256, 0.1f);
    for (int i = 0; i < 10; ++i)
        recorder.ring().push (block.data(), block.data(), 256);
    waitFor ([&] { return readWav (file).dataBytes == 10 * 256 * 6; });
    const auto w = readWav (file);  // as a crash would leave it
    CHECK (w.ok);
    CHECK (w.rate == 44100);
    CHECK (w.dataBytes == 10 * 256 * 6);
    CHECK (recorder.status().recording);
    recorder.stop();
    std::filesystem::remove_all (dir);
}

TEST_CASE ("a long recording continues in a second part file", "[recorder]")
{
    const auto dir = tempFolder ("parts");
    const auto file = dir / "show.wav";
    ShowRecorder recorder (4096);
    recorder.setMaxDataBytes (6 * 1000);  // 1000 frames a file
    REQUIRE (recorder.start (file, 48000.0).empty());
    std::vector<float> block (500);
    for (int b = 0; b < 5; ++b)
    {
        std::fill (block.begin(), block.end(), 0.1f * static_cast<float> (b));
        recorder.ring().push (block.data(), block.data(), 500);
        waitFor ([&] { return recorder.ring().waiting() == 0; });
    }
    recorder.stop();
    CHECK (partFile (file, 2).filename() == "show part 2.wav");
    const auto one = readWav (file), two = readWav (partFile (file, 2)), three = readWav (partFile (file, 3));
    REQUIRE ((one.ok && two.ok && three.ok));
    CHECK (one.dataBytes == 6000);
    CHECK (two.dataBytes == 6000);
    CHECK (three.dataBytes == 3000);
    CHECK (three.samples.front() == as24 (0.4f));  // nothing lost or repeated at the joins
    CHECK (recorder.status().frames == 2500);
    std::filesystem::remove_all (dir);
}

TEST_CASE ("the show recorder reports a folder it can't write to", "[recorder]")
{
    const auto dir = tempFolder ("blocked");
    std::filesystem::create_directories (dir);
    std::ofstream (dir / "not-a-folder") << "x";
    ShowRecorder recorder (1024);
    const auto error = recorder.start (dir / "not-a-folder" / "show.wav", 48000.0);
    CHECK_THAT (error, Catch::Matchers::ContainsSubstring ("Couldn't create"));
    CHECK_FALSE (recorder.status().recording);
    CHECK_FALSE (recorder.ring().armed());
    CHECK (recorder.start (dir / "show.wav", 0.0).find ("no audio device") != std::string::npos);
    std::filesystem::remove_all (dir);
}

TEST_CASE ("a second recording starts clean", "[recorder]")
{
    const auto dir = tempFolder ("again");
    ShowRecorder recorder (4096);
    std::vector<float> block (100, 0.5f);
    REQUIRE (recorder.start (dir / "one.wav", 48000.0).empty());
    recorder.ring().push (block.data(), block.data(), 100);
    recorder.stop();
    recorder.ring().arm (true);  // a block arriving between recordings...
    recorder.ring().push (block.data(), block.data(), 100);
    recorder.ring().arm (false);
    REQUIRE (recorder.start (dir / "two.wav", 48000.0).empty());
    recorder.stop();
    CHECK (readWav (dir / "one.wav").dataBytes == 600);
    CHECK (readWav (dir / "two.wav").dataBytes == 0);  // ...isn't in the next one
    CHECK (recorder.status().frames == 0);
    std::filesystem::remove_all (dir);
}
