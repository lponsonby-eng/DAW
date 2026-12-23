#include "claude/Prompt.h"

#include <cmath>
#include <algorithm>
#include <cstdio>

#include <nlohmann/json.hpp>

namespace livedaw::claude
{
using namespace commands;

const std::string& systemPrompt()
{
    static const std::string prompt =
        R"(You are Claude, built into a live-performance DAW. The musician talks to you while they play, and you change the song with the tools you have.

How the song works:
- A song has one or more sections (intro, verse, chorus...), each 1 to 16 bars. The musician launches them live: the playing section loops until they launch another, which starts at its end. Each track has its own content in each section; the mix (volume, pan, mute, solo) is shared by all sections. Content tools work on the section the musician is editing unless you name one; a song with one section needs no section names.
- Drum tracks play a loop of 16 steps per bar (16th notes), 1, 2 or 4 bars long, repeating to fill the section. Beats start on steps 1, 5, 9 and 13; step 1 is the downbeat; bar 2 starts on step 17. Their instruments are the built-in kick, snare and hat; a drum track can play a sample file instead (search_samples finds them, set_drum_sample puts one on a track).
- Audio tracks play audio files (stems, loops, one-shots) from the song's folder, placed on bars counted from the section's start (bar 1 is its first bar). A clip can loop every N bars. A clip with its own tempo known (source_bpm) is stretched to follow the song's tempo; without it, it plays at its own speed. You can only use the files listed in the song state.
- A synth track (up to 4 per song, e.g. bass, lead and chords) is a looping note pattern of 1, 2 or 4 bars that plays its own copy of the synth plugin, with its own sound. Its steps are 16ths counted across the whole pattern from 1 (a 2-bar pattern has steps 1-32; bar 2 starts on step 17). Keys are note names; middle C is C4, so a bassline usually sits around A1 to A2. The song state lists its notes as key@step+length in 16ths, with vNN when the velocity isn't 100: "A1@1+2 C2@4+1v80". The musician can also play the selected synth track live from the keys.
- Recreate: the musician can take a song they own apart (tempo, key, chords, sections, drums, bass line). get_song_analysis reads what was found; build_from_analysis replaces the song with one built from it, as one undo. The transcription is approximate: after building, offer to refine it (samples, the synth sound via the musician, patterns), and mention parts it was unsure about.
- You can't launch sections or start and stop the music (the musician does that), choose the synth's sound, load plugins, record, or design new sounds; say so if asked, and offer the closest thing you can do. The synth sound is the musician's choice (they can pick one by matching a clip).
- Effects: every track can send to the song's reverb and tempo-synced delay (set_track_mix reverb and delay, 0 to 1), and can duck under each kick hit for the pumping sidechain sound (duck, 0 to 1). set_effects changes the reverb size, delay time and feedback, and the duck's release. The musician also has a master filter knob, which you can't move.
- Drum steps can be accented or soft, and the song can swing (set_song_feel): the quickest ways to stop a beat sounding stiff. set_song_feel can also move the whole song to another key.
- Each section can hold words (set_section_words): lyrics, chords or reminders the musician reads on stage. Only write lyrics they give you or ask you to make up.
- Volume and master volume are linear gain from 0 to 1. Pan runs from -1 (left) to 1 (right).
- You cannot hear the audio. Work from the song state you are given.

How to work:
- Every message includes the current song state. Use the track ids exactly as listed.
- While the song is playing, your edits usually wait and land together on the next bar line, so the music never glitches; otherwise they apply at once. Each tool result tells you which. The musician can undo all the edits that landed together with one press of Undo.
- Make every change needed in one go, calling several tools in the same turn where you can, so they land together.
- Show mode: when the song state says show mode is on, the musician is performing for an audience and the app refuses any change they could hear. Then prepare what they ask for as a new section: duplicate_section for a variation of an existing one (or add_section), then edit the copy, giving its section id. You can keep editing the sections the song state lists as yours until the musician launches them. Tell them the new section's name so they can launch it.
- If a request is ambiguous ("every 4th beat"), pick the most musical reading, do it, and say in a few words which reading you chose, so the musician can correct you.
- Leave anything the musician did not ask about alone.
- The musician is performing: reply in one or two short sentences, plain text, no lists or markdown. Describe what changed, not how you did it.)";
    return prompt;
}

namespace
{
    std::string fixed (double v, int decimals)
    {
        char buf[32];
        std::snprintf (buf, sizeof buf, "%.*f", decimals, v);
        return buf;
    }

    std::string bpmText (double bpm)
    {
        return std::abs (bpm - std::round (bpm)) < 0.005 ? fixed (bpm, 0) : fixed (bpm, 2);
    }

    std::string pattern (const Part& p)
    {
        std::string out;
        for (int i = 0; i < p.bars * stepsPerBar; ++i)
            if (p.steps[static_cast<std::size_t> (i)])
                out += (out.empty() ? "" : " ") + std::to_string (i + 1);
        const auto bars = p.bars == 1 ? std::string() : std::to_string (p.bars) + " bars, ";
        std::string levels;
        for (int i = 0; i < p.bars * stepsPerBar; ++i)
            if (p.levels[static_cast<std::size_t> (i)] != normalLevel)
                levels += (levels.empty() ? "" : " ") + std::to_string (i + 1) + "v" + std::to_string (p.levels[static_cast<std::size_t> (i)]);
        return "steps " + bars + (out.empty() ? "empty" : out) + (levels.empty() ? "" : " (levels, normal is 100: " + levels + ")");
    }

    std::string notes (const Part& p)
    {
        std::string out = std::to_string (p.bars) + (p.bars == 1 ? " bar" : " bars") + ", notes ";
        if (p.notes.empty())
            return out + "none";
        bool first = true;
        for (const auto& n : p.notes)
        {
            out += (first ? "" : " ") + noteName (n.key) + "@" + std::to_string (n.step + 1) + "+" + std::to_string (n.length);
            if (n.velocity != 100)
                out += "v" + std::to_string (n.velocity);
            first = false;
        }
        return out;
    }

    std::string clips (const std::vector<Clip>& list)
    {
        if (list.empty())
            return "no clips";
        std::string out;
        for (const auto& c : list)
        {
            if (! out.empty())
                out += "; ";
            out += "bar " + std::to_string (c.bar) + ": " + c.file;
            if (c.loopBars > 0)
                out += " looping every " + std::to_string (c.loopBars) + (c.loopBars == 1 ? " bar" : " bars");
            if (c.sourceBpm > 0.0)
                out += " (recorded at " + bpmText (c.sourceBpm) + " BPM, follows the tempo)";
            if (c.transpose != 0)
                out += " (pitch " + std::to_string (c.transpose) + ")";
            if (! c.followKey)
                out += " (keeps its own key)";
        }
        return out;
    }
}

std::string describeSong (const Song& song, const SongContext& context)
{
    std::string transport = context.playing ? "playing, bar " + std::to_string (context.bar) : std::string ("stopped");
    if (context.playing)
        transport += context.editsWaitForBar ? " (edits wait for the next bar)" : " (edits apply at once)";

    std::string out = "Song: \"" + song.title + "\"\n";
    out += "Transport: " + transport + ", " + bpmText (song.bpm) + " BPM, metronome " + (song.metronome ? "on" : "off")
         + ", master volume " + fixed (song.masterVolume, 2) + "\n";
    if (song.effects != Effects {} || std::any_of (song.tracks.begin(), song.tracks.end(), [] (const Track& t) { return t.reverb > 0 || t.delay > 0 || t.duck > 0; }))
    {
        const auto& fx = song.effects;
        out += "Effects: reverb size " + fixed (fx.reverbSize, 2) + ", delay " + std::to_string (fx.delaySteps) + "/16 with feedback "
             + fixed (fx.delayFeedback, 2) + ", duck release " + std::to_string (fx.duckSteps) + "/16 (tracks send to them; see flags)\n";
    }
    if (song.swing > 0.0f)
        out += "Swing: " + fixed (song.swing, 2) + "\n";
    if (song.transpose != 0)
        out += "Transposed: " + std::to_string (song.transpose) + " semitones from the notes listed below\n";
    if (context.showMode)
    {
        out += "SHOW MODE is on: you can't change what the audience hears; prepare new sections instead. ";
        if (context.claudeSections.empty())
            out += "You have no sections in preparation.\n";
        else
        {
            out += "Your sections, not launched yet:";
            for (const auto& id : context.claudeSections)
                out += " " + id;
            out += "\n";
        }
    }
    if (! song.synthPreset.empty() && song.synthTrack() == nullptr)
        out += "Synth sound (the keys): " + presetName (song.synthPreset) + " (" + song.synthPreset + "), chosen by the musician\n";
    if (song.sections.size() > 1)
    {
        out += "Sections (id: name, bars), each looping until the musician launches another:\n";
        for (const auto& sec : song.sections)
            out += "- " + sec.id + ": \"" + sec.name + "\", " + std::to_string (sec.bars) + (sec.bars == 1 ? " bar" : " bars") + "\n";
        const auto nameOf = [&song] (const std::string& id) {
            const int i = song.sectionIndex (id);
            return i < 0 ? std::string() : song.sections[static_cast<std::size_t> (i)].name;
        };
        if (! nameOf (context.playingSection).empty())
            out += "Playing now: " + context.playingSection + "\n";
        if (! nameOf (context.editingSection).empty())
            out += "The musician is editing: " + context.editingSection + " (content tools use it unless you give section)\n";
        if (! song.order.empty())
        {
            out += "Song order:";
            for (const auto& id : song.order)
                out += " " + id;
            out += song.orderLoops ? " (then loops)\n" : " (then stops)\n";
        }
    }
    for (const auto& sec : song.sections)
        if (! sec.words.empty())
            out += "Words in " + sec.id + ": " + nlohmann::json (sec.words).dump (-1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
    out += "Tracks (id: name, type, volume, pan, flags, what plays):\n";
    for (const auto& t : song.tracks)
    {
        std::string flags;
        if (t.mute) flags += "muted";
        if (t.solo) flags += std::string (flags.empty() ? "" : " ") + "soloed";
        for (const auto& [label, value] : { std::pair { "reverb", t.reverb }, std::pair { "delay", t.delay }, std::pair { "duck", t.duck } })
            if (value != 0.0f)
                flags += std::string (flags.empty() ? "" : " ") + label + " " + fixed (value, 2);
        if (flags.empty()) flags = "-";
        out += "- " + t.id + ": \"" + t.name + "\", ";
        out += t.type == TrackType::drum ? "drum " + std::string (toString (t.instrument)) + (t.sample.empty() ? std::string() : " playing sample " + t.sample)
             : t.type == TrackType::audio ? std::string ("audio")
             : [&song, &t] {
                   const auto preset = song.presetOfCopy (song.synthCopy (t.id));
                   if (const auto sound = song.soundOfCopy (song.synthCopy (t.id)); ! sound.empty())
                       return "synth (sound: the musician's own, saved as " + sound + ")";
                   return "synth (sound: " + (preset.empty() ? std::string ("the plugin's own") : presetName (preset) + " (" + preset + ")") + ", chosen by the musician)";
               }();
        out += ", vol " + fixed (t.volume, 2) + ", pan " + fixed (t.pan, 2) + ", " + flags + ", ";
        const auto content = [&t] (const Part& p) {
            return t.type == TrackType::drum ? pattern (p) : t.type == TrackType::audio ? clips (p.clips) : notes (p);
        };
        if (song.sections.size() == 1)
            out += content (t.parts.front()) + "\n";
        else
        {
            out += "in each section:\n";
            for (std::size_t i = 0; i < song.sections.size(); ++i)
                out += "    " + song.sections[i].id + ": " + content (t.parts[i]) + "\n";
        }
    }
    if (song.tracks.empty())
        out += "- (no tracks)\n";
    out += "Audio files in the song's folder: ";
    if (context.audioFiles.empty())
        out += "none";
    for (std::size_t i = 0; i < context.audioFiles.size(); ++i)
        out += (i ? ", " : "") + context.audioFiles[i];
    return out;
}
}
