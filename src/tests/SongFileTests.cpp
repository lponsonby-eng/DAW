#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "commands/Command.h"
#include "commands/SongFile.h"

#include <filesystem>
#include <fstream>
#include <sstream>

using namespace livedaw::commands;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace
{
std::string readText (const fs::path& p)
{
    std::ifstream in (p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

std::string errorFor (const std::string& text)
{
    const auto r = songFromJson (text);
    CHECK_FALSE (r.song.has_value());
    return r.error;
}

const std::string minimal = R"({"format": "livedaw-song", "version": 1, "bpm": 120, "tracks": []})";

std::string withTrack (const std::string& track)
{
    return R"({"format": "livedaw-song", "version": 1, "bpm": 120, "tracks": [)" + track + "]}";
}
}

TEST_CASE ("the one-loop song (saved before sections) round-trips byte for byte", "[songfile]")
{
    const fs::path example = fs::path (LIVEDAW_SONGS_DIR) / "one-loop.json";
    const auto text = readText (example);
    REQUIRE_FALSE (text.empty());
    const auto loaded = songFromJson (text);
    INFO (loaded.error);
    REQUIRE (loaded.song.has_value());
    CHECK (loaded.song->title == "One loop: four on the floor");
    CHECK (loaded.song->bpm == 124);
    REQUIRE (loaded.song->tracks.size() == 6);
    CHECK (loaded.song->tracks[0].volume == 0.9f);
    CHECK (loaded.song->tracks[4].type == TrackType::audio);
    CHECK (loaded.song->tracks[4].parts[0].clips == std::vector<Clip> { { "audio/bass-loop.wav", 1, 1 } });
    // A 2-bar riff for the synth plugin (phase 9), in A minor like the bass loop.
    const auto& synth = loaded.song->tracks[5];
    CHECK (synth.type == TrackType::synth);
    CHECK (synth.parts[0].bars == 2);
    REQUIRE (synth.parts[0].notes.size() == 12);
    CHECK (synth.parts[0].notes[0] == Note { 0, 45, 2, 110 });  // A2 on step 1
    CHECK (songToJson (*loaded.song) == text);
}

TEST_CASE ("the example song has an intro, verse and chorus, and round-trips byte for byte", "[songfile][sections]")
{
    const auto text = readText (fs::path (LIVEDAW_SONGS_DIR) / "example.json");
    const auto loaded = songFromJson (text);
    INFO (loaded.error);
    REQUIRE (loaded.song.has_value());
    const auto& song = *loaded.song;
    REQUIRE (song.sections.size() == 3);
    CHECK (song.sections[0].name == "Intro");
    CHECK (song.sections[1].bars == 8);
    CHECK (song.order == std::vector<std::string> { "intro", "verse", "chorus", "verse", "chorus" });
    CHECK (song.tracks[1].parts[2].bars == 2);         // the chorus snare has a fill in its second bar
    CHECK (song.tracks[4].parts[0].clips.empty());     // no bass in the intro
    CHECK (song.tracks[5].parts[0].notes.size() == 12);  // the synth riff plays in the intro
    CHECK (song.tracks[5].delay == 0.3f);              // effects (phase 16): delay on the riff,
    CHECK (song.tracks[4].duck == 0.6f);               // the bass pumping on the kick
    REQUIRE (song.synthTracks().size() == 2);          // a second synth (phase 16b): chords in the chorus
    CHECK (song.tracks[6].parts[2].notes.size() == 12);
    CHECK (song.tracks[6].parts[0].notes.empty());
    CHECK (songToJson (song) == text);
}

TEST_CASE ("any song survives save and load unchanged", "[songfile]")
{
    auto song = defaultSong();
    song.title = "Ünïcode \"quotes\" and\nnewlines";
    song.bpm = 123.45;
    song.metronome = true;
    song.masterVolume = 0.123f;
    song.tracks[1].pan = -0.77f;
    song.tracks[2].mute = true;
    song.tracks[0].solo = true;
    song.tracks[0].volume = 1.0f / 3.0f;
    song.tracks.push_back ({});
    song.tracks.back().id = "empty";
    song.tracks.back().name = "No steps";
    Track audio;
    audio.id = "stem";
    audio.name = "Stem";
    audio.type = TrackType::audio;
    audio.volume = 0.65f;
    audio.parts[0].clips = { { "audio/bass loop.wav", 1, 2 }, { "audio/fill.flac", 9, 0 } };
    song.tracks.push_back (audio);
    song.synthPreset = "Basses/Bass 1.fxp";
    conform (song);  // as every command leaves a song

    const auto text = songToJson (song);
    const auto back = songFromJson (text);
    INFO (back.error);
    REQUIRE (back.song.has_value());
    CHECK (*back.song == song);
    CHECK (songToJson (*back.song) == text);
}

TEST_CASE ("files save atomically and load back", "[songfile]")
{
    const auto dir = fs::temp_directory_path() / ("livedaw-songfile-test-" + std::to_string (std::rand()));
    fs::create_directories (dir);
    const auto file = dir / "song.json";
    auto song = defaultSong();
    CHECK (saveSongFile (file, song).empty());
    song.bpm = 140;
    CHECK (saveSongFile (file, song).empty());  // over an existing file
    CHECK_FALSE (fs::exists (dir / "song.json.saving"));
    const auto loaded = loadSongFile (file);
    REQUIRE (loaded.song.has_value());
    CHECK (*loaded.song == song);
    CHECK_THAT (loadSongFile (dir / "missing.json").error, ContainsSubstring ("couldn't open"));
    fs::remove_all (dir);
}

TEST_CASE ("optional fields take sensible defaults", "[songfile]")
{
    const auto r = songFromJson (withTrack (R"({"id": "k", "type": "drum", "instrument": "kick"})"));
    INFO (r.error);
    REQUIRE (r.song.has_value());
    const auto& t = r.song->tracks[0];
    CHECK (t.name == "k");
    CHECK (t.volume == 0.7f);
    CHECK (t.pan == 0.0f);
    CHECK_FALSE (t.mute);
    CHECK (t.parts[0].steps == Pattern {});
    CHECK (songFromJson (minimal).song.has_value());
}

TEST_CASE ("bad song files are refused with the place and the problem", "[songfile]")
{
    CHECK_THAT (errorFor ("{ not json"), ContainsSubstring ("not valid JSON"));
    CHECK_THAT (errorFor (R"({"format": "something-else", "version": 1, "bpm": 120, "tracks": []})"), ContainsSubstring ("isn't a Live DAW song"));
    CHECK_THAT (errorFor (R"({"format": "livedaw-song", "version": 9, "bpm": 120, "tracks": []})"), ContainsSubstring ("newer Live DAW"));
    CHECK_THAT (errorFor (R"({"format": "livedaw-song", "version": 1, "tracks": []})"), ContainsSubstring ("bpm is missing"));
    CHECK_THAT (errorFor (R"({"format": "livedaw-song", "version": 1, "bpm": 300, "tracks": []})"), ContainsSubstring ("bpm must be a number from 40 to 240"));
    CHECK_THAT (errorFor (R"({"format": "livedaw-song", "version": 1, "bpm": 120, "tempo": 1, "tracks": []})"), ContainsSubstring ("unknown key \"tempo\""));
    CHECK_THAT (errorFor (withTrack (R"({"id": "k", "type": "drum", "instrument": "kick", "volume": 2})")),
                ContainsSubstring ("tracks[0].volume must be a number from 0 to 1"));
    CHECK_THAT (errorFor (withTrack (R"({"id": "k", "type": "drum", "instrument": "cowbell"})")),
                ContainsSubstring ("tracks[0].instrument must be one of: kick, snare, hat"));
    CHECK_THAT (errorFor (withTrack (R"({"id": "k", "type": "drum", "instrument": "kick", "steps": [0, 17]})")),
                ContainsSubstring ("tracks[0].steps must be a list of step numbers from 1 to 16"));
    CHECK_THAT (errorFor (withTrack (R"({"id": "k", "type": "drum", "instrument": "kick"}, {"id": "k", "type": "drum", "instrument": "hat"})")),
                ContainsSubstring ("tracks[1].id \"k\" is used by another track"));
    CHECK_THAT (errorFor (withTrack (R"({"id": "k", "type": "midi"})")), ContainsSubstring ("tracks[0].type must be \"drum\", \"audio\" or \"synth\""));
    CHECK_THAT (errorFor (withTrack (R"({"id": "k", "type": "audio", "instrument": "kick"})")),
                ContainsSubstring ("tracks[0] has an unknown key \"instrument\""));
    CHECK_THAT (errorFor (withTrack (R"({"id": "b", "type": "audio", "clips": [{"file": "../secret.wav", "bar": 1}]})")),
                ContainsSubstring ("tracks[0].clips[0].file must be a path inside the song's folder"));
    CHECK_THAT (errorFor (withTrack (R"({"id": "b", "type": "audio", "clips": [{"file": "a.wav", "bar": 0}]})")),
                ContainsSubstring ("tracks[0].clips[0].bar must be a whole number from 1 to 9999"));
    CHECK_THAT (errorFor (withTrack (R"({"id": "b", "type": "audio", "clips": [{"file": "a.wav", "bar": 1, "loopBars": 1.5}]})")),
                ContainsSubstring ("tracks[0].clips[0].loopBars must be a whole number from 0 to 64"));
    CHECK_THAT (errorFor (withTrack (R"({"id": "b", "type": "audio", "clips": [{"file": "a.wav", "bar": 3}, {"file": "b.wav", "bar": 3}]})")),
                ContainsSubstring ("tracks[0].clips[1].bar 3 is the start of another clip"));
    CHECK_THAT (errorFor (withTrack (R"({"id": "b", "type": "audio", "clips": [{"file": "a.wav", "bar": 1, "gain": 2}]})")),
                ContainsSubstring ("tracks[0].clips[0] has an unknown key \"gain\""));
    CHECK_THAT (errorFor (R"({"format": "livedaw-song", "version": 1, "bpm": 120, "synth": {"preset": "../x.fxp"}, "tracks": []})"),
                ContainsSubstring ("synth.preset must be a preset's path inside Surge's patches folder"));
    CHECK_THAT (errorFor (R"({"format": "livedaw-song", "version": 1, "bpm": 120, "synth": {"patch": "a.fxp"}, "tracks": []})"),
                ContainsSubstring ("synth has an unknown key \"patch\""));
    CHECK_THAT (errorFor (R"({"format": "livedaw-song", "version": 1, "bpm": 120, "synth": "Bass 1", "tracks": []})"),
                ContainsSubstring ("synth must be an object"));
    CHECK_THAT (errorFor (withTrack (R"({"id": "k", "type": "drum", "instrument": "kick", "colour": "red"})")),
                ContainsSubstring ("tracks[0] has an unknown key \"colour\""));
}

TEST_CASE ("audio tracks are written with one clip per line", "[songfile]")
{
    Song song;
    Track t;
    t.id = "bass";
    t.name = "Bass";
    t.type = TrackType::audio;
    t.volume = 0.8f;
    t.parts[0].clips = { { "audio/bass.wav", 1, 2 } };
    song.tracks.push_back (t);
    const auto text = songToJson (song);
    CHECK_THAT (text, ContainsSubstring (R"(      "type": "audio",)"));
    CHECK_THAT (text, ContainsSubstring (R"(      "clips": [
        { "file": "audio/bass.wav", "bar": 1, "loopBars": 2 }
      ])"));
    CHECK_FALSE (text.find ("steps") != std::string::npos);
    CHECK_FALSE (text.find ("instrument") != std::string::npos);
}

TEST_CASE ("the synth preset is saved only when there is one", "[songfile]")
{
    auto song = defaultSong();
    CHECK (songToJson (song).find ("synth") == std::string::npos);  // older files stay byte for byte
    song.synthPreset = "Pads/Pad 1.fxp";
    const auto text = songToJson (song);
    INFO (text);
    CHECK (text.find ("\"preset\": \"Pads/Pad 1.fxp\"") != std::string::npos);
    CHECK (text.find ("\"synth\"") < text.find ("\"tracks\""));
    CHECK (songFromJson (text).song->synthPreset == "Pads/Pad 1.fxp");
}

TEST_CASE ("credits: saved only when a song has them, as version 7, and round-trip", "[songfile][credits]")
{
    auto song = livedaw::commands::defaultSong();
    REQUIRE (song.credits.empty());
    CHECK (livedaw::commands::songToJson (song).find ("credits") == std::string::npos);

    using livedaw::commands::AddCredit;
    using livedaw::commands::Credit;
    song = livedaw::commands::apply (song, AddCredit { Credit { "samples/freesound/7 Vinyl.wav", "Vinyl crackle", "user7", "CC BY", "https://freesound.org/s/7/" } });
    song = livedaw::commands::apply (song, AddCredit { Credit { "samples/freesound/9 Hat.wav", "Hat", "", "CC0", "" } });
    REQUIRE (song.credits.size() == 2);
    const auto text = livedaw::commands::songToJson (song);
    CHECK (text.find ("\"version\": 7") != std::string::npos);
    const auto back = livedaw::commands::songFromJson (text);
    INFO (back.error);
    REQUIRE (back.song.has_value());
    CHECK (back.song->credits == song.credits);
    CHECK (livedaw::commands::songToJson (*back.song) == text);

    // The same file again replaces its credit; one without a title is ignored.
    song = livedaw::commands::apply (song, AddCredit { Credit { "samples/freesound/7 Vinyl.wav", "Vinyl crackle 2", "user7", "CC BY", "u" } });
    song = livedaw::commands::apply (song, AddCredit { Credit { "x.wav", "", "", "", "" } });
    REQUIRE (song.credits.size() == 2);
    CHECK (song.credits.back().title == "Vinyl crackle 2");
}

TEST_CASE ("bad credits are refused with the place", "[songfile][credits]")
{
    auto song = livedaw::commands::apply (livedaw::commands::defaultSong(),
                                          livedaw::commands::AddCredit { { "a.wav", "A", "", "CC0", "" } });
    auto text = livedaw::commands::songToJson (song);
    const auto bad = text.replace (text.find ("\"title\": \"A\""), 12, "\"title\": 5");
    const auto load = livedaw::commands::songFromJson (bad);
    CHECK_FALSE (load.song.has_value());
    CHECK (load.error.find ("credits[0].title") != std::string::npos);
}
