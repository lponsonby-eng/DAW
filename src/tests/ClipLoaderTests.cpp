// The background loader's bookkeeping, with a fake decoder (no JUCE needed).

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "clips/ClipLoader.h"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>

using namespace livedaw;
using namespace std::chrono_literals;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace
{
struct TempFolder
{
    fs::path path;
    TempFolder()
    {
        static int n = 0;
        path = fs::temp_directory_path() / ("livedaw-loader-" + std::to_string (std::hash<std::thread::id>{} (std::this_thread::get_id())) + "-" + std::to_string (n++));
        fs::remove_all (path);
        fs::create_directories (path / "audio");
    }
    ~TempFolder() { std::error_code ec; fs::remove_all (path, ec); }
    void touch (const std::string& file) const { std::ofstream (path / file) << "x"; }
};

/** Pretends to decode: a file becomes length-100 audio whose first sample is the sample rate. */
struct FakeDecoder
{
    std::atomic<int> calls { 0 };
    std::map<std::string, std::shared_future<void>> gates;  // block named files until released

    Decoder fn()
    {
        return [this] (const fs::path& file, double rate) -> DecodeResult {
            ++calls;
            if (const auto it = gates.find (file.filename().string()); it != gates.end())
                it->second.wait();
            if (file.extension() == ".bad")
                return { nullptr, "not audio" };
            auto a = std::make_shared<DecodedAudio>();
            a->left.assign (100, static_cast<float> (rate));
            return { a, {} };
        };
    }
};

void settle (ClipLoader& loader)
{
    REQUIRE (loader.waitUntilIdle (5s));
}
}

TEST_CASE ("the loader decodes wanted files in the background and builds a bank", "[loader]")
{
    TempFolder dir;
    dir.touch ("audio/a.wav");
    dir.touch ("b.wav");
    FakeDecoder fake;
    ClipLoader loader (fake.fn());
    loader.setSampleRate (48000);
    loader.want (dir.path, { "audio/a.wav", "b.wav" });
    CHECK (loader.loadingCount() == 2);
    settle (loader);
    CHECK (loader.poll());
    CHECK_FALSE (loader.poll());  // nothing new

    const auto bank = loader.bank();
    CHECK (bank->sampleRate == 48000);
    REQUIRE (bank->find (clipFileHash ("audio/a.wav")) != nullptr);
    CHECK (bank->find (clipFileHash ("audio/a.wav"))->left[0] == 48000.0f);
    CHECK (bank->find (clipFileHash ("b.wav")) != nullptr);
    CHECK (loader.status ("b.wav")->state == ClipLoader::State::ready);
    CHECK (loader.totalBytes() == 2 * 100 * sizeof (float));
    CHECK_FALSE (loader.status ("other.wav").has_value());
}

TEST_CASE ("missing, undecodable and unsaved files are reported, not fatal", "[loader]")
{
    TempFolder dir;
    dir.touch ("broken.bad");
    FakeDecoder fake;
    ClipLoader loader (fake.fn());
    loader.setSampleRate (48000);
    loader.want (dir.path, { "missing.wav", "broken.bad" });
    settle (loader);
    loader.poll();
    CHECK_THAT (loader.status ("missing.wav")->error, ContainsSubstring ("file not found"));
    CHECK (loader.status ("broken.bad")->state == ClipLoader::State::failed);
    CHECK (loader.status ("broken.bad")->error == "not audio");
    CHECK (loader.bank()->entries.empty());

    loader.want ({}, { "a.wav" });  // a new song, not saved yet
    settle (loader);
    loader.poll();
    CHECK_THAT (loader.status ("a.wav")->error, ContainsSubstring ("save the song first"));
}

TEST_CASE ("files kept between edits aren't reloaded; dropped files leave the bank", "[loader]")
{
    TempFolder dir;
    dir.touch ("a.wav");
    dir.touch ("b.wav");
    FakeDecoder fake;
    ClipLoader loader (fake.fn());
    loader.setSampleRate (48000);
    loader.want (dir.path, { "a.wav", "b.wav" });
    settle (loader);
    loader.poll();
    const auto* a = loader.bank()->find (clipFileHash ("a.wav"));

    loader.want (dir.path, { "a.wav" });
    CHECK (loader.poll());  // the bank changed: b is gone
    settle (loader);
    loader.poll();
    CHECK (fake.calls == 2);
    CHECK (loader.bank()->find (clipFileHash ("b.wav")) == nullptr);
    CHECK (loader.bank()->find (clipFileHash ("a.wav")) == a);  // the same audio, shared
}

TEST_CASE ("a new sample rate reloads everything at that rate", "[loader]")
{
    TempFolder dir;
    dir.touch ("a.wav");
    FakeDecoder fake;
    ClipLoader loader (fake.fn());
    loader.want (dir.path, { "a.wav" });  // no rate yet: waits
    CHECK (loader.loadingCount() == 1);
    loader.setSampleRate (44100);
    settle (loader);
    loader.poll();
    CHECK (loader.bank()->find (clipFileHash ("a.wav"))->left[0] == 44100.0f);
    loader.setSampleRate (96000);
    CHECK (loader.bank()->entries.empty());  // the old rate's audio is no use
    settle (loader);
    loader.poll();
    CHECK (loader.bank()->sampleRate == 96000);
    CHECK (loader.bank()->find (clipFileHash ("a.wav"))->left[0] == 96000.0f);
}

TEST_CASE ("a load that finishes after its song was closed is ignored", "[loader]")
{
    TempFolder first, second;
    first.touch ("slow.wav");
    second.touch ("slow.wav");
    FakeDecoder fake;
    std::promise<void> release;
    fake.gates["slow.wav"] = release.get_future().share();
    ClipLoader loader (fake.fn());
    loader.setSampleRate (48000);
    loader.want (first.path, { "slow.wav" });
    std::this_thread::sleep_for (20ms);   // let the loader start on it
    loader.want (second.path, {});        // another song, which doesn't use it
    release.set_value();
    settle (loader);
    loader.poll();
    CHECK (loader.bank()->entries.empty());
    CHECK_FALSE (loader.status ("slow.wav").has_value());
}
