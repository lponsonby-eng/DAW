#include "controllers/Router.h"

#include "engine/Engine.h"

namespace livedaw::controllers
{
RouteTable::RouteTable (const Mapping& mapping) : mappingName (mapping.name)
{
    notes.fill (-1);
    ccs.fill (-1);
    programs.fill (-1);
    mmc.fill (-1);
    realtime.fill (-1);
    const auto count = std::min<std::size_t> (mapping.bindings.size(), maxBindings);
    bindings.assign (mapping.bindings.begin(), mapping.bindings.begin() + static_cast<std::ptrdiff_t> (count));
    for (std::size_t i = count; i-- > 0;)  // earlier bindings win, as when loading
    {
        const auto& b = bindings[i];
        const auto index = static_cast<std::int16_t> (i);
        if (b.kind == ControlKind::mmc)
        {
            if (b.number >= 0 && b.number < 16)
                mmc[static_cast<std::size_t> (b.number)] = index;
            continue;
        }
        if (b.kind == ControlKind::realtime)
        {
            if (b.number >= 0xF0 && b.number <= 0xFF)
                realtime[static_cast<std::size_t> (b.number - 0xF0)] = index;
            continue;
        }
        auto& grid = b.kind == ControlKind::note ? notes : b.kind == ControlKind::cc ? ccs : programs;
        if (b.number < 0 || b.number > 127)
            continue;
        for (int ch = 1; ch <= 16; ++ch)
            if (b.channel == 0 || b.channel == ch)
                grid[static_cast<std::size_t> ((ch - 1) * 128 + b.number)] = index;
    }
}

int RouteTable::find (ControlKind kind, int channel, int number) const noexcept
{
    switch (kind)
    {
        case ControlKind::mmc:
            return number >= 0 && number < 16 ? mmc[static_cast<std::size_t> (number)] : -1;
        case ControlKind::realtime:
            return number >= 0xF0 && number <= 0xFF ? realtime[static_cast<std::size_t> (number - 0xF0)] : -1;
        case ControlKind::note:
        case ControlKind::cc:
        case ControlKind::program:
            break;
    }
    if (channel < 1 || channel > 16 || number < 0 || number > 127)
        return -1;
    const auto& grid = kind == ControlKind::note ? notes : kind == ControlKind::cc ? ccs : programs;
    return grid[static_cast<std::size_t> ((channel - 1) * 128 + number)];
}

bool Router::identify (const std::uint8_t* bytes, int size, ControlEvent& e) noexcept
{
    if (bytes == nullptr || size < 1)
        return false;
    e.size = static_cast<std::uint8_t> (std::min (size, 3));
    for (int i = 0; i < e.size; ++i)
        e.bytes[static_cast<std::size_t> (i)] = bytes[i];
    e.channel = 0;

    const auto status = bytes[0];
    if (status >= 0xF8)
    {
        if (status != 0xFA && status != 0xFB && status != 0xFC)
            return false;  // clock, active sensing
        e.control = ControlKind::realtime;
        e.number = status;
        return true;
    }
    if (status == 0xF0)
    {
        // MMC: F0 7F <device> 06 <command> F7
        if (size < 6 || bytes[1] != 0x7F || bytes[3] != 0x06)
            return false;
        e.control = ControlKind::mmc;
        e.number = bytes[4];
        return true;
    }
    if (status < 0x80 || status >= 0xF0 || size < 2)
        return false;
    e.channel = static_cast<std::uint8_t> ((status & 0x0F) + 1);
    e.number = bytes[1];
    switch (status & 0xF0)
    {
        case 0x90:
        case 0x80: e.control = ControlKind::note; return size >= 3;
        case 0xB0: e.control = ControlKind::cc; return size >= 3;
        case 0xC0: e.control = ControlKind::program; return true;
        default:   return false;  // aftertouch, pitch bend: the plugin's
    }
}

void Router::push (const ControlEvent& e) noexcept
{
    if (! events.push (e))
        droppedCount.fetch_add (1, std::memory_order_relaxed);
}

bool Router::handle (const std::uint8_t* bytes, int size, double timeSeconds) noexcept
{
    if (bytes == nullptr || size < 1)
        return false;

    ControlEvent e;
    if (! identify (bytes, size, e))
        return false;
    bool press = false;    // a button going down
    bool release = false;  // a button coming up (claimed, but does nothing)
    int value = 0;
    switch (e.control)
    {
        case ControlKind::realtime:
        case ControlKind::mmc:
        case ControlKind::program:
            press = true;
            break;
        case ControlKind::note:
            press = (bytes[0] & 0xF0) == 0x90 && bytes[2] > 0;
            release = ! press;
            break;
        case ControlKind::cc:
            value = bytes[2];
            press = value > 0;
            release = value == 0;
            break;
    }

    const auto* t = table();
    const int index = t == nullptr ? -1 : t->find (e.control, e.channel, e.number);
    if (index < 0)
        return false;

    const auto& b = t->binding (index);
    e.binding = index;
    e.track = b.track;
    e.action = b.action;

    if (isKnob (b.action))
    {
        switch (b.knob)
        {
            case KnobMode::absolute:
                e.kind = ControlEvent::Kind::absolute;
                e.value = value;
                break;
            case KnobMode::relative:
                e.kind = ControlEvent::Kind::delta;
                e.value = value < 64 ? value : value - 128;
                break;
            case KnobMode::relativeOffset:
                e.kind = ControlEvent::Kind::delta;
                e.value = value - 64;
                break;
        }
        push (e);
        return true;
    }

    if (isHeld (b.action))
    {
        // Held macros act on the MIDI thread, like PANIC: on while down, off when let go.
        if (b.action == Action::beatRepeat)
            engine.setBeatRepeat (press);
        else
            engine.setEchoThrow (press);
        e.kind = press ? ControlEvent::Kind::press : ControlEvent::Kind::ignored;
        e.direct = true;
        push (e);
        return true;
    }

    if (release || ! press)
    {
        e.kind = ControlEvent::Kind::ignored;  // claimed so the plugin doesn't get it; nothing to do
        push (e);
        return true;
    }

    // A button press. A second press of a double-tap binding soon after the first does the other action.
    auto& last = lastPress[static_cast<std::size_t> (index)];
    if (b.doubleTap && timeSeconds - last <= doubleTapSeconds)
    {
        e.action = *b.doubleTap;
        last = -1.0e9;  // a third tap starts over
    }
    else
    {
        last = timeSeconds;
    }
    e.kind = ControlEvent::Kind::press;

    switch (e.action)
    {
        case Action::panic:    engine.panic(); e.direct = true; break;
        case Action::play:     engine.play(); e.direct = true; break;
        case Action::stop:     engine.stop(); e.direct = true; break;
        case Action::playStop:
            if (engine.isPlaying())
                engine.stop();
            else
                engine.play();
            e.direct = true;
            break;
        default:
            break;
    }
    push (e);
    return true;
}
}
