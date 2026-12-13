// What Claude is told: the system prompt and the song state sent with every message.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "claude/Prompt.h"

using namespace livedaw;
using namespace livedaw::claude;
using Catch::Matchers::ContainsSubstring;

TEST_CASE ("the default song, stopped", "[prompt]")
{
    const auto text = describeSong (commands::defaultSong(), {});
    CHECK (text ==
           "Song: \"New song\"\n"
           "Transport: stopped, 110 BPM, metronome off, master volume 0.80\n"
           "Tracks (id: name, type, volume, pan, flags, what plays):\n"
           "- kick: \"Kick\", drum kick, vol 0.90, pan 0.00, -, steps 1 5 9 13\n"
           "- snare: \"Snare\", drum snare, vol 0.70, pan 0.10, -, steps 5 13\n"
           "- hat: \"Hi-hat\", drum hat, vol 0.50, pan -0.30, -, steps 1 3 5 7 9 11 13 15\n"
           "Audio files in the song's folder: none");
}

TEST_CASE ("effects are described once a song uses them", "[prompt]")
{
    auto song = commands::defaultSong();
    song.tracks[0].duck = 0.6f;
    song.tracks[2].reverb = 0.25f;
    song.effects.delaySteps = 4;
    const auto text = describeSong (song, {});
    CHECK_THAT (text, ContainsSubstring ("Effects: reverb size 0.50, delay 4/16 with feedback 0.35, duck release 2/16"));
    CHECK_THAT (text, ContainsSubstring ("vol 0.90, pan 0.00, duck 0.60, steps"));
    CHECK_THAT (text, ContainsSubstring ("pan -0.30, reverb 0.25, steps"));
}

TEST_CASE ("playing, with an audio track, flags and files", "[prompt]")
{
    auto song = commands::defaultSong();
    song.bpm = 123.5;
    song.metronome = true;
    song.tracks[1].mute = true;
    song.tracks[1].solo = true;
    song.tracks[2].parts[0].steps = {};
    commands::Track bass;
    bass.id = "bass";
    bass.name = "Bass loop";
    bass.type = commands::TrackType::audio;
    bass.parts[0].clips = { { "audio/bass-loop.wav", 1, 4 }, { "audio/fill.wav", 9, 1 }, { "audio/hit.wav", 17, 0 } };
    song.tracks.push_back (bass);

    SongContext context;
    context.playing = true;
    context.bar = 12;
    context.audioFiles = { "audio/bass-loop.wav", "audio/fill.wav" };
    const auto text = describeSong (song, context);
    CHECK (text.find ("Transport: playing, bar 12 (edits wait for the next bar), 123.50 BPM, metronome on") != std::string::npos);
    CHECK (text.find ("- snare: \"Snare\", drum snare, vol 0.70, pan 0.10, muted soloed, steps 5 13\n") != std::string::npos);
    CHECK (text.find ("- hat: \"Hi-hat\", drum hat, vol 0.50, pan -0.30, -, steps empty\n") != std::string::npos);
    CHECK (text.find ("- bass: \"Bass loop\", audio, vol 0.70, pan 0.00, -, bar 1: audio/bass-loop.wav looping every 4 bars; "
                      "bar 9: audio/fill.wav looping every 1 bar; bar 17: audio/hit.wav\n") != std::string::npos);
    CHECK (text.find ("Audio files in the song's folder: audio/bass-loop.wav, audio/fill.wav") != std::string::npos);

    CHECK (text.find ("Synth sound") == std::string::npos);
    song.synthPreset = "Basses/Bass 1.fxp";
    CHECK (describeSong (song, context).find ("Synth sound (the keys): Bass 1 (Basses/Bass 1.fxp), chosen by the musician\n") != std::string::npos);

    context.editsWaitForBar = false;
    CHECK (describeSong (song, context).find ("bar 12 (edits apply at once)") != std::string::npos);
}

TEST_CASE ("the system prompt is fixed text", "[prompt]")
{
    CHECK (&systemPrompt() == &systemPrompt());
    CHECK (systemPrompt().find ("live-performance DAW") != std::string::npos);
    CHECK (systemPrompt().find ("next bar line") != std::string::npos);
}
