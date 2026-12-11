#include "controllers/Learn.h"

#include <algorithm>

namespace livedaw::controllers
{
namespace
{
    std::string controlText (const Binding& b)
    {
        switch (b.kind)
        {
            case ControlKind::note:     return "note " + std::to_string (b.number) + " ch" + std::to_string (b.channel);
            case ControlKind::cc:       return "CC " + std::to_string (b.number) + " ch" + std::to_string (b.channel);
            case ControlKind::program:  return "program " + std::to_string (b.number) + " ch" + std::to_string (b.channel);
            case ControlKind::mmc:      return "MMC " + std::to_string (b.number);
            case ControlKind::realtime: return b.number == 0xFA ? "MIDI start" : b.number == 0xFB ? "MIDI continue" : "MIDI stop";
        }
        return {};
    }
}

LearnResult learn (const Mapping& mapping, ControlKind kind, int channel, int number, Action action, int track)
{
    LearnResult r;
    Binding b;
    b.kind = kind;
    b.number = number;
    b.channel = kind == ControlKind::mmc || kind == ControlKind::realtime ? 0 : std::clamp (channel, 1, 16);
    b.action = action;
    b.track = isTrackAction (action)     ? std::clamp (track, 1, maxTrackNumber)
            : isSectionAction (action) ? std::clamp (track, 1, maxSectionNumber)
                                       : 0;

    if (isKnob (action) && kind != ControlKind::cc)
    {
        r.problem = std::string (toString (action)) + " needs a knob or fader (a CC); that was a " + controlText (b);
        return r;
    }

    auto m = mapping;
    for (const auto& old : m.bindings)
        if (sameControl (old, b) && (old.action == Action::panic || old.doubleTap == Action::panic) && action != Action::panic)
        {
            r.problem = controlText (b) + " is PANIC's control; choose another, or edit the mapping file";
            return r;
        }
    std::erase_if (m.bindings, [&b] (const Binding& old) { return sameControl (old, b); });
    m.bindings.push_back (b);
    r.description = controlText (b) + " -> " + std::string (toString (action)) + (b.track > 0 ? " track " + std::to_string (b.track) : "");
    r.mapping = std::move (m);
    return r;
}

Mapping mappingForDevice (const std::string& deviceName)
{
    Mapping m;
    m.name = deviceName;
    m.match = { deviceName };
    return m;
}
}
