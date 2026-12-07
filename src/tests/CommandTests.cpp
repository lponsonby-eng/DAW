#include <catch2/catch_test_macros.hpp>

#include "commands/Command.h"

#include <cmath>
#include <limits>

using namespace livedaw::commands;

TEST_CASE ("tempo is clamped and rounded; an invalid tempo changes nothing", "[commands]")
{
    const auto song = defaultSong();
    CHECK (apply (song, SetTempo { 1000.0 }).bpm == maxBpm);
    CHECK (apply (song, SetTempo { 1.0 }).bpm == minBpm);
    CHECK (apply (song, SetTempo { 123.456 }).bpm == 123.46);
    CHECK (apply (song, SetTempo { std::numeric_limits<double>::quiet_NaN() }) == song);
}

TEST_CASE ("toggling a step changes one step on one track only", "[commands]")
{
    const auto song = defaultSong();
    const auto next = apply (song, ToggleStep { "kick", 1 });
    CHECK (next.tracks[0].steps[1] == ! song.tracks[0].steps[1]);
    int changed = 0;
    for (int i = 0; i < stepsPerBar; ++i)
        changed += next.tracks[0].steps[static_cast<std::size_t> (i)] != song.tracks[0].steps[static_cast<std::size_t> (i)];
    CHECK (changed == 1);
    CHECK (next.tracks[1] == song.tracks[1]);
    CHECK (apply (song, ToggleStep { "kick", 16 }) == song);
}

TEST_CASE ("track changes apply only what is given, clamped", "[commands]")
{
    const auto song = defaultSong();
    TrackChanges changes;
    changes.pan = -3.0f;
    changes.mute = true;
    const auto next = apply (song, UpdateTrack { "hat", changes });
    CHECK (next.tracks[2].pan == -1.0f);
    CHECK (next.tracks[2].mute);
    CHECK (next.tracks[2].volume == song.tracks[2].volume);
    CHECK (apply (song, UpdateTrack { "bass", changes }) == song);
}

TEST_CASE ("adding and removing tracks", "[commands]")
{
    const auto song = defaultSong();
    Track t;
    t.id = uniqueTrackId (song, "Kick!");
    t.name = "Kick!";
    CHECK (t.id == "kick-2");
    const auto added = apply (song, AddTrack { t });
    CHECK (added.tracks.size() == 4);
    CHECK (apply (added, AddTrack { t }) == added);  // duplicate id: no change
    CHECK (apply (added, RemoveTrack { "kick-2" }) == song);
    CHECK (uniqueTrackId (song, "  Sub Bass  ") == "sub-bass");
    CHECK (uniqueTrackId (song, "???") == "track");
}

TEST_CASE ("master volume is clamped", "[commands]")
{
    CHECK (apply (defaultSong(), SetMasterVolume { 2.0f }).masterVolume == 1.0f);
    CHECK (apply (defaultSong(), SetMasterVolume { -1.0f }).masterVolume == 0.0f);
}
