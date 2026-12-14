#include "controllers/ControlActions.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace livedaw::controllers
{
namespace
{
    std::string fixed (double v, int decimals)
    {
        char buf[32];
        std::snprintf (buf, sizeof buf, "%.*f", decimals, v);
        return buf;
    }

    struct Target
    {
        double current = 0.0, low = 0.0, high = 1.0, step = 0.01;
        int decimals = 2;
        std::string label, key;
    };
}

ActionResult ControlActions::apply (const ControlEvent& e, const commands::Song& song, float filterNow)
{
    ActionResult r;
    if (e.kind == ControlEvent::Kind::ignored)
    {
        r.note = "(release)";
        return r;
    }

    const commands::Track* track = nullptr;
    if (isTrackAction (e.action))
    {
        if (e.track < 1 || e.track > static_cast<int> (song.tracks.size()))
        {
            r.note = "no track " + std::to_string (e.track) + " in this song";
            return r;
        }
        track = &song.tracks[static_cast<std::size_t> (e.track - 1)];
    }

    switch (e.action)
    {
        case Action::panic:    r.note = "PANIC"; return r;
        case Action::play:     r.note = "play"; return r;
        case Action::stop:     r.note = "stop"; return r;
        case Action::playStop: r.note = "play/stop"; return r;
        case Action::undo:         r.kind = ActionResult::Kind::undo; r.note = "undo"; return r;
        case Action::redo:         r.kind = ActionResult::Kind::redo; r.note = "redo"; return r;
        case Action::cancelQueued: r.kind = ActionResult::Kind::cancelQueued; r.note = "cancel queued edits"; return r;
        case Action::record:       r.kind = ActionResult::Kind::record; r.note = "record"; return r;
        case Action::nextSection:  r.kind = ActionResult::Kind::launchSection; r.note = "next section"; return r;
        case Action::nextSong:     r.kind = ActionResult::Kind::nextSong; r.note = "next song"; return r;
        case Action::beatRepeat:   r.note = "beat repeat (while held)"; return r;  // done on the MIDI thread
        case Action::echoThrow:    r.note = "echo throw (while held)"; return r;
        case Action::none:         r.note = "(double-tap only)"; return r;
        case Action::launchSection:
            if (e.track < 1 || e.track > static_cast<int> (song.sections.size()))
            {
                r.note = "no section " + std::to_string (e.track) + " in this song";
                return r;
            }
            r.kind = ActionResult::Kind::launchSection;
            r.section = e.track - 1;
            r.note = "launch " + song.sections[static_cast<std::size_t> (r.section)].name;
            return r;
        case Action::metronome:
            r.kind = ActionResult::Kind::edit;
            r.command = commands::SetMetronome { ! song.metronome };
            r.label = song.metronome ? "Metronome off" : "Metronome on";
            r.note = r.label;
            return r;
        case Action::trackMute:
        case Action::trackSolo:
        {
            const bool mute = e.action == Action::trackMute;
            commands::TrackChanges c;
            if (mute)
                c.mute = ! track->mute;
            else
                c.solo = ! track->solo;
            r.kind = ActionResult::Kind::edit;
            r.command = commands::UpdateTrack { track->id, c };
            r.label = track->name + (mute ? (*c.mute ? " mute" : " unmute") : (*c.solo ? " solo" : " unsolo"));
            r.note = r.label;
            return r;
        }
        case Action::trackVolume:
        case Action::trackPan:
        case Action::masterVolume:
        case Action::tempo:
            break;
        case Action::filter:
        {
            // No pickup: the filter isn't part of the song, and the engine smooths any jump.
            const double v = e.kind == ControlEvent::Kind::delta ? std::clamp (filterNow + e.value * 0.02, -1.0, 1.0)
                                                                 : std::clamp ((e.value - 64) / 63.0, -1.0, 1.0);
            r.kind = ActionResult::Kind::filter;
            r.filter = static_cast<float> (std::abs (v) < 0.02 ? 0.0 : v);  // the middle of the knob is fully open
            r.note = r.filter == 0.0f ? "filter open" : (r.filter < 0 ? "filter low-pass " : "filter high-pass ") + fixed (std::abs (r.filter) * 100.0, 0) + "%";
            return r;
        }
    }

    // Knobs.
    Target t;
    switch (e.action)
    {
        case Action::trackVolume:
            t = { track->volume, 0.0, 1.0, 0.01, 2, track->name + " volume", "vol:" + track->id };
            break;
        case Action::trackPan:
            t = { track->pan, -1.0, 1.0, 0.02, 2, track->name + " pan", "pan:" + track->id };
            break;
        case Action::masterVolume:
            t = { song.masterVolume, 0.0, 1.0, 0.01, 2, "Master volume", "master" };
            break;
        default:  // tempo
            t = { song.bpm, commands::minBpm, commands::maxBpm, 1.0, 0, "Tempo", "tempo" };
            break;
    }

    double value = 0.0;
    if (e.kind == ControlEvent::Kind::delta)
    {
        value = std::clamp (t.current + e.value * t.step, t.low, t.high);
        pickup.erase (e.binding);  // relative knobs can't jump; forget any absolute state
    }
    else
    {
        switch (e.action)
        {
            case Action::trackPan: value = std::clamp ((e.value - 64) / 63.0, -1.0, 1.0); break;
            case Action::tempo:    value = std::clamp (tempoKnobLow + e.value, t.low, t.high); break;
            default:               value = e.value / 127.0; break;
        }
        const double range = t.high - t.low;
        auto& p = pickup[e.binding];
        if (p.engaged && p.last && std::abs (*p.last - t.current) > 0.03 * range)
            p.engaged = false;  // changed elsewhere (the UI, undo): pick it up again
        if (! p.engaged)
        {
            const bool near = std::abs (value - t.current) <= 0.02 * range;
            const bool crossed = p.last && (*p.last - t.current) * (value - t.current) <= 0.0;
            p.engaged = near || crossed;
        }
        p.last = value;
        if (! p.engaged)
        {
            r.note = t.label + ": pickup, turn " + (value < t.current ? "up" : "down") + " to " + fixed (t.current, t.decimals)
                   + " (knob at " + fixed (value, t.decimals) + ")";
            return r;
        }
    }

    r.kind = ActionResult::Kind::edit;
    r.label = t.label + " " + fixed (value, t.decimals);
    r.coalesceKey = t.key;
    r.note = r.label;
    switch (e.action)
    {
        case Action::trackVolume: { commands::TrackChanges c; c.volume = static_cast<float> (value); r.command = commands::UpdateTrack { track->id, c }; break; }
        case Action::trackPan:    { commands::TrackChanges c; c.pan = static_cast<float> (value);    r.command = commands::UpdateTrack { track->id, c }; break; }
        case Action::masterVolume: r.command = commands::SetMasterVolume { static_cast<float> (value) }; break;
        default:                   r.command = commands::SetTempo { value }; break;
    }
    return r;
}
}
