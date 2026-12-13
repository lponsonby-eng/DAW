// Phase 13: reading and searching the sample index. See docs/phase13-samples.md.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "samples/SampleIndex.h"

using namespace livedaw::samples;
using Catch::Matchers::ContainsSubstring;

namespace
{
const char* indexText = R"({
 "format": "livedaw-sample-index", "version": 1, "scanned": "2026-12-13T10:00:00",
 "folders": ["D:/Samples"],
 "samples": [
  {"path": "D:/Samples/909/BD 01.wav", "name": "BD 01", "folder": "909", "role": "kick", "roleFrom": "name", "kind": "one-shot", "seconds": 0.42, "peakDb": -0.5},
  {"path": "D:/Samples/909/OH 01.wav", "name": "OH 01", "folder": "909", "role": "hat", "roleFrom": "name", "kind": "one-shot", "seconds": 0.6},
  {"path": "D:/Samples/909/CH 01.wav", "name": "CH 01", "folder": "909", "role": "hat", "roleFrom": "name", "kind": "one-shot", "seconds": 0.1},
  {"path": "D:/Samples/House/Kick Punchy.wav", "name": "Kick Punchy", "folder": "House", "role": "kick", "kind": "one-shot", "seconds": 0.3},
  {"path": "D:/Samples/Loops/Bass Loop 124 Am.wav", "name": "Bass Loop 124 Am", "folder": "Loops", "role": "bass", "kind": "loop", "seconds": 7.74, "bpm": 124.0, "key": "A minor"},
  {"path": "D:/Samples/Loops/Bass Loop 100 C.wav", "name": "Bass Loop 100 C", "folder": "Loops", "role": "bass", "kind": "loop", "seconds": 9.6, "bpm": 100.0, "key": "C major"},
  {"path": "D:/Samples/misc/take7.wav", "name": "take7", "folder": "misc", "role": "kick", "roleFrom": "sound", "kind": "one-shot", "seconds": 0.5},
  {"name": "no path: dropped"}
 ],
 "skipped": [{"path": "D:/Samples/bad.wav", "reason": "x"}]
})";

Index loaded()
{
    std::string error;
    auto index = parseIndex (indexText, error);
    INFO (error);
    REQUIRE (index.has_value());
    return *index;
}

std::vector<std::string> names (const std::vector<const Sample*>& results)
{
    std::vector<std::string> out;
    for (const auto* s : results)
        out.push_back (s->name);
    return out;
}
}

TEST_CASE ("the sample index is read, dropping entries it can't use", "[samples][index]")
{
    const auto index = loaded();
    REQUIRE (index.samples.size() == 7);
    CHECK (index.skipped == 1);
    CHECK (index.folders == std::vector<std::string> { "D:/Samples" });
    const auto& loop = index.samples[4];
    CHECK (loop.loop);
    CHECK (loop.bpm == 124.0);
    CHECK (loop.key == "A minor");
    CHECK_FALSE (index.samples[6].roleFromName);

    std::string error;
    CHECK_FALSE (parseIndex ("{", error).has_value());
    CHECK_THAT (error, ContainsSubstring ("valid JSON"));
    CHECK_FALSE (parseIndex (R"({"format": "livedaw-song"})", error).has_value());
    CHECK_THAT (error, ContainsSubstring ("isn't a sample index"));
    CHECK_FALSE (parseIndex (R"({"format": "livedaw-sample-index", "version": 2})", error).has_value());
    CHECK_THAT (error, ContainsSubstring ("scan again"));
}

TEST_CASE ("searching samples by words, role, kind, tempo and key", "[samples][index]")
{
    const auto index = loaded();
    // Every word must match; names beat folders; role words count.
    CHECK (names (search (index, { .text = "909 kick" })) == std::vector<std::string> { "BD 01" });
    CHECK (names (search (index, { .text = "open hat" })) == std::vector<std::string> { "OH 01" });
    CHECK (names (search (index, { .text = "closed hihat" })) == std::vector<std::string> { "CH 01" });
    CHECK (names (search (index, { .text = "punchy" })) == std::vector<std::string> { "Kick Punchy" });
    // A role guessed from the name ranks above one guessed from the sound.
    const auto kicks = names (search (index, { .text = "kick" }));
    REQUIRE (kicks.size() == 3);
    CHECK (kicks.back() == "take7");
    CHECK (search (index, { .role = "hat" }).size() == 2);
    CHECK (search (index, { .loop = true }).size() == 2);
    // Tempo and key preferences rank, they don't filter.
    CHECK (names (search (index, { .text = "bass loop", .bpm = 100.0 })).front() == "Bass Loop 100 C");
    CHECK (names (search (index, { .text = "bass loop", .bpm = 62.0 })).front() == "Bass Loop 124 Am");  // half time
    CHECK (names (search (index, { .text = "bass", .key = "A minor" })).front() == "Bass Loop 124 Am");
    CHECK (search (index, { .text = "trumpet" }).empty());
    CHECK (search (index, { .limit = 2 }).size() == 2);
}

TEST_CASE ("results for Claude carry the path and the useful facts", "[samples][index]")
{
    const auto index = loaded();
    const auto j = resultsForClaude (search (index, { .text = "bass loop 124" }));
    REQUIRE (j.size() == 1);
    CHECK (j[0]["path"] == "D:/Samples/Loops/Bass Loop 124 Am.wav");
    CHECK (j[0]["kind"] == "loop");
    CHECK (j[0]["bpm"] == 124.0);
    CHECK (j[0]["key"] == "A minor");
    CHECK (describe (index.samples[4]) == "Bass Loop 124 Am  \xc2\xb7  bass  \xc2\xb7  loop 124 BPM  \xc2\xb7  7.7 s  \xc2\xb7  A minor");
    CHECK (describe (index.samples[0]) == "BD 01  \xc2\xb7  kick  \xc2\xb7  0.4 s");
}
