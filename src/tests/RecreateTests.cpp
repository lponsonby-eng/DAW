#include "commands/Command.h"
#include "commands/CommandStore.h"
#include "recreate/Recreate.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

using namespace livedaw;
using namespace livedaw::recreate;
using Catch::Matchers::ContainsSubstring;
using nlohmann::json;

namespace
{
json analysisJson()
{
    return json::parse (R"({
      "format": "livedaw-song-analysis", "version": 1, "analyser": 1,
      "source": "My Song.wav", "duration": 61.2, "tempo": 124.04, "firstDownbeat": 0.37, "bars": 32,
      "key": "A minor", "chords": ["Am","Am","Am","Am","Am","Am","Am","Am","F","F","F","F","F","F","F","F"],
      "stems": false,
      "sections": [ {"group":"intro","start":0,"bars":4}, {"group":"verse","start":4,"bars":8},
                    {"group":"chorus","start":12,"bars":8}, {"group":"verse","start":20,"bars":8},
                    {"group":"chorus","start":28,"bars":8} ],
      "groups": [
        {"id":"intro","name":"Intro","bars":4,
         "drums":{"bars":1,"kick":[0,8],"snare":[],"hat":[2,6,10,14],"confidence":0.8},
         "bass":null, "riff":null, "audio":{"original":"slices/intro.wav"}},
        {"id":"verse","name":"Verse","bars":8,
         "drums":{"bars":2,"kick":[0,4,8,12,16,20,24,28],"snare":[4,12,20,28,31],"hat":[2,6],"confidence":0.95},
         "bass":{"bars":1,"notes":[{"step":0,"key":45,"length":6,"velocity":100},{"step":8,"key":48,"length":6}],"confidence":0.9},
         "riff":null, "audio":{"original":"slices/verse.wav"}},
        {"id":"chorus","name":"Chorus","bars":8,
         "drums":{"bars":1,"kick":[0,4,8,12],"snare":[4,12],"hat":[0,2,4,6,8,10,12,14],"confidence":0.97},
         "bass":{"bars":1,"notes":[{"step":0,"key":41,"length":8},{"step":8,"key":43,"length":8}],"confidence":0.85},
         "riff":null, "audio":{"original":"slices/chorus.wav"}}
      ],
      "notes": ["No stems: Demucs isn't installed."]
    })");
}

Analysis parsed()
{
    auto p = parseAnalysis (analysisJson());
    REQUIRE (p.analysis);
    return *p.analysis;
}
}

TEST_CASE ("song analyses are read and checked", "[recreate]")
{
    const auto a = parsed();
    CHECK (a.source == "My Song.wav");
    CHECK (a.groups.size() == 3);
    CHECK (a.sections.size() == 5);
    REQUIRE (a.findGroup ("verse"));
    CHECK (a.findGroup ("verse")->drums->snare == std::vector<int> { 4, 12, 20, 28, 31 });
    CHECK (a.findGroup ("verse")->bass->notes[1].velocity == 100);
    CHECK_FALSE (a.findGroup ("intro")->bass);
    CHECK (a.notes.size() == 1);

    const auto broken = [] (auto change) {
        auto j = analysisJson();
        change (j);
        return parseAnalysis (j).error;
    };
    CHECK_THAT (broken ([] (json& j) { j["format"] = "other"; }), ContainsSubstring ("isn't a song analysis"));
    CHECK_THAT (broken ([] (json& j) { j["version"] = 2; }), ContainsSubstring ("newer"));
    CHECK_THAT (broken ([] (json& j) { j["tempo"] = 900; }), ContainsSubstring ("tempo"));
    CHECK_THAT (broken ([] (json& j) { j["sections"][0]["group"] = "nope"; }), ContainsSubstring ("isn't there"));
    CHECK_THAT (broken ([] (json& j) { j["groups"][1]["drums"]["bars"] = 3; }), ContainsSubstring ("1, 2 or 4"));
    CHECK_THAT (broken ([] (json& j) { j["groups"][1]["bass"]["notes"][0]["key"] = 200; }), ContainsSubstring ("key"));
    CHECK_THAT (broken ([] (json& j) { j["groups"][2]["id"] = "verse"; }), ContainsSubstring ("repeated"));
    CHECK_THAT (broken ([] (json& j) { j.erase ("groups"); }), ContainsSubstring ("groups"));
    CHECK_THAT (parseAnalysis (json::array()).error, ContainsSubstring ("can't be used"));
    // A slice path that could leave the analysis folder is dropped, not followed.
    auto j = analysisJson();
    j["groups"][0]["audio"]["original"] = "../../secret.wav";
    CHECK (parseAnalysis (j).analysis->groups[0].audio.empty());
}

TEST_CASE ("a song is built from an analysis", "[recreate]")
{
    const auto a = parsed();
    auto current = commands::defaultSong();
    current.synthPreset = "Basses/Bass 1.fxp";
    current.masterVolume = 0.6f;
    const auto song = buildSong (a, {}, current);

    CHECK (song.title == "My Song (recreated)");
    CHECK (song.bpm == 124.0);
    CHECK (song.synthPreset == "Basses/Bass 1.fxp");
    CHECK (song.masterVolume == 0.6f);
    REQUIRE (song.sections.size() == 3);
    CHECK (song.sections[0] == commands::Section { "intro", "Intro", 4 });
    CHECK (song.sections[1] == commands::Section { "verse", "Verse", 8 });
    CHECK (song.order == std::vector<std::string> { "intro", "verse", "chorus", "verse", "chorus" });

    // Drums: kick, snare and hat, each with its pattern per section.
    REQUIRE (song.tracks.size() == 4);
    const auto* kick = song.findTrack ("kick");
    REQUIRE (kick);
    CHECK (kick->parts[1].bars == 2);
    CHECK (kick->parts[1].steps == commands::patternFromSteps ({ 0, 4, 8, 12, 16, 20, 24, 28 }));
    CHECK (song.findTrack ("snare")->parts[1].steps[31]);
    CHECK (song.findTrack ("hat")->parts[2].steps == commands::patternFromSteps ({ 0, 2, 4, 6, 8, 10, 12, 14 }));

    // The bass on the synth track; the intro has none.
    const auto* synth = song.synthTrack();
    REQUIRE (synth);
    CHECK (synth->name == "Bass");
    CHECK (synth->parts[0].notes.empty());
    CHECK (synth->parts[1].notes == std::vector<commands::Note> { { 0, 45, 6, 100 }, { 8, 48, 6, 100 } });

    // The build goes through conform unchanged.
    auto conformed = song;
    commands::conform (conformed);
    CHECK (conformed == song);
}

TEST_CASE ("build choices: drums, synth part, the original as audio", "[recreate]")
{
    const auto a = parsed();
    const auto current = commands::defaultSong();

    BuildOptions noDrums;
    noDrums.drums = false;
    noDrums.synth = SynthPart::none;
    CHECK (buildSong (a, noDrums, current).tracks.empty());

    BuildOptions riff;
    riff.synth = SynthPart::riff;  // there's no riff without stems
    CHECK (synthPart (a, riff) == SynthPart::none);
    CHECK (buildSong (a, riff, current).synthTrack() == nullptr);

    BuildOptions audio;
    audio.audio = AudioParts::original;
    audio.audioFolder = "recreate/my-song";
    CHECK (slicesUsed (a, audio) == std::vector<std::string> { "slices/intro.wav", "slices/verse.wav", "slices/chorus.wav" });
    const auto song = buildSong (a, audio, current);
    const auto* original = song.findTrack ("original");
    REQUIRE (original);
    CHECK (original->type == commands::TrackType::audio);
    CHECK (original->parts[1].clips == std::vector<commands::Clip> { { "recreate/my-song/verse.wav", 1, 8 } });

    // Stems asked for but not made: the original instead.
    audio.audio = AudioParts::stems;
    CHECK (buildSong (a, audio, current).findTrack ("original") != nullptr);
    CHECK (slicesUsed (a, BuildOptions {}).empty());
}

TEST_CASE ("with stems, each stem gets an audio track and the riff can go on the synth", "[recreate]")
{
    auto j = analysisJson();
    j["stems"] = true;
    for (auto& g : j["groups"])
    {
        for (const auto* stem : { "drums", "bass", "vocals", "other" })
            g["audio"][stem] = "slices/" + g["id"].get<std::string>() + "-" + stem + ".wav";
        g["riff"] = json::parse (R"({"bars":1,"notes":[{"step":2,"key":72,"length":2}],"confidence":0.7})");
    }
    const auto a = *parseAnalysis (j).analysis;
    BuildOptions o;
    o.audio = AudioParts::stems;
    o.synth = SynthPart::riff;
    const auto song = buildSong (a, o, commands::defaultSong());
    CHECK (song.findTrack ("vocals-stem") != nullptr);
    CHECK (song.findTrack ("vocals-stem")->name == "Vocals (stem)");
    CHECK (song.findTrack ("original") == nullptr);
    CHECK (slicesUsed (a, o).size() == 12);
    CHECK (song.synthTrack()->name == "Riff");
    CHECK (song.synthTrack()->parts[0].notes == std::vector<commands::Note> { { 2, 72, 2, 100 } });
}

TEST_CASE ("a build replaces the song as one undo", "[recreate]")
{
    commands::CommandStore store { commands::defaultSong(), [] { return 0.0; } };
    const auto before = store.present();
    const auto built = buildSong (parsed(), {}, before);
    REQUIRE (store.commit ({ commands::ReplaceSong { built } }, "Recreate My Song"));
    CHECK (store.present() == built);
    REQUIRE (store.undo());
    CHECK (store.present() == before);
}

TEST_CASE ("the analysis is described for Claude", "[recreate]")
{
    const auto text = describe (parsed());
    CHECK_THAT (text, ContainsSubstring ("124.04 BPM, A minor, 32 bars"));
    CHECK_THAT (text, ContainsSubstring ("Song order: Intro Verse Chorus Verse Chorus"));
    CHECK_THAT (text, ContainsSubstring ("Verse (id verse, 8 bars): chords Am Am Am Am F F F F"));
    CHECK_THAT (text, ContainsSubstring ("bass (1 bar, sure 90%): A2@1x6 C3@9x6"));
    CHECK_THAT (text, ContainsSubstring ("No stems"));
}
