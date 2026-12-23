#include "samples/UseSound.h"

#include <algorithm>
#include <cmath>

namespace livedaw::samples
{
using namespace commands;

int loopLength (double seconds, double bpm)
{
    if (seconds <= 0.0 || bpm < 20.0)
        return 0;
    return std::clamp (static_cast<int> (std::lround (seconds * bpm / 240.0)), 1, maxLoopBars);
}

ToolOutcome planSound (const Sound& sound, const std::string& trackId, const Song& song, const std::string& editedSection)
{
    ToolOutcome plan;
    const auto fail = [] (std::string why) { return ToolOutcome { ToolOutcome::Kind::error, {}, {}, std::move (why) }; };
    const int section = std::max (0, song.sectionIndex (editedSection));
    const auto& sec = song.sections[static_cast<std::size_t> (section)];

    Clip clip;
    clip.file = sound.file;
    if (sound.loop)
    {
        clip.loopBars = loopLength (sound.seconds, sound.bpm);
        clip.sourceBpm = clip.loopBars > 0 ? sound.bpm : 0.0;
        clip.followKey = ! sound.key.empty();
    }

    if (trackId.empty())
    {
        Track t;
        t.name = sound.name.substr (0, 40);
        while (! t.name.empty() && t.name.size() == 40 && (static_cast<unsigned char> (sound.name.size() > 40 ? sound.name[t.name.size()] : 0) & 0xc0) == 0x80)
            t.name.pop_back();  // don't cut a character in half
        if (t.name.empty())
            t.name = "Sound";
        t.id = uniqueTrackId (song, t.name);
        t.volume = 0.8f;
        t.parts.assign (song.sections.size(), Part {});
        const bool audio = sound.loop || sound.seconds > 4.0;
        if (audio)
        {
            t.type = TrackType::audio;
            t.parts[static_cast<std::size_t> (section)].clips = { clip };
        }
        else
        {
            t.instrument = sound.role == "snare" || sound.role == "clap" ? Instrument::snare
                         : sound.role == "hat" || sound.role == "cymbal" ? Instrument::hat : Instrument::kick;
            t.sample = sound.file;
        }
        plan.commands.push_back (AddTrack { t });
        plan.label = "Add track " + t.name;
    }
    else
    {
        const auto* track = song.findTrack (trackId);
        if (track == nullptr)
            return fail ("That track is gone.");
        if (track->type == TrackType::synth)
            return fail (track->name + " plays notes, not sound files. Drop it on a drum or audio track, or below the tracks for a new one.");
        if (track->type == TrackType::drum)
        {
            plan.commands.push_back (SetDrumSample { trackId, sound.file });
            plan.label = track->name + ": sample " + sound.name;
        }
        else
        {
            auto clips = track->parts[static_cast<std::size_t> (section)].clips;
            for (const auto& c : clips)
                clip.bar = std::max (clip.bar, c.bar + std::max (1, c.loopBars));
            if (clip.bar > sec.bars)
                return fail ("There's no room after the clips on " + track->name + " in " + sec.name + ". Remove one, or drop it below the tracks for a new track.");
            clips.push_back (clip);
            plan.commands.push_back (SetClips { trackId, clips, sec.id });
            plan.label = track->name + " clip " + sound.name;
        }
    }
    if (sound.credit && ! sound.credit->title.empty())
        plan.commands.push_back (AddCredit { *sound.credit });
    plan.kind = ToolOutcome::Kind::edit;
    return plan;
}
}
