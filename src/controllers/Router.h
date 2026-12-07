#pragma once

#include "controllers/Mapping.h"
#include "engine/SpscQueue.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace livedaw
{
class Engine;
}

namespace livedaw::controllers
{
/** One mapping compiled into lookup tables: MIDI message -> binding, without searching.
    Immutable once built; build it on the message thread. */
class RouteTable
{
public:
    static constexpr int maxBindings = 512;  // bindings past this are ignored

    explicit RouteTable (const Mapping&);

    /** Binding index, or -1. channel is 1-16 (ignored for mmc and realtime). */
    int find (ControlKind kind, int channel, int number) const noexcept;
    const Binding& binding (int index) const noexcept { return bindings[static_cast<std::size_t> (index)]; }
    const std::string& name() const noexcept { return mappingName; }

private:
    using Grid = std::array<std::int16_t, 16 * 128>;
    Grid notes {}, ccs {}, programs {};
    std::array<std::int16_t, 16> mmc {}, realtime {};  // by MMC command byte; by status byte - 0xF0
    std::vector<Binding> bindings;
    std::string mappingName;
};

/** What the message thread should do with a control: one per handled MIDI message. */
struct ControlEvent
{
    enum class Kind : std::uint8_t { press, absolute, delta, ignored };
    Kind kind = Kind::press;
    Action action = Action::panic;   // after any double tap
    int binding = -1;                // index in the table, for pickup state; -1 if not mapped
    int track = 0;
    int value = 0;                   // absolute: 0-127; delta: steps, + or -
    bool direct = false;             // already carried out on the MIDI thread (PANIC, transport)
    std::array<std::uint8_t, 3> bytes {};  // the message (first bytes), for the MIDI monitor
    std::uint8_t size = 0;
    ControlKind control = ControlKind::cc;
    std::uint8_t channel = 0;        // 1-16, 0 for none
    std::uint8_t number = 0;
};

/**
 * Turns one device's MIDI into actions, on the thread MIDI arrives on.
 *
 * PANIC, play and stop are carried out at once, by setting the engine's atomic
 * flags, so they work even when the message thread is stuck. Everything a
 * binding handles is also queued (lock-free) for the message thread, which
 * turns song actions into commands and shows each message in the MIDI
 * monitor. Messages no binding claims are left for the caller to pass to the
 * plugin.
 *
 * handle() never allocates or locks.
 */
class Router
{
public:
    static constexpr double doubleTapSeconds = 0.4;

    explicit Router (Engine& e) : engine (e) { lastPress.fill (-1.0e9); }

    /** Any thread. The table must stay alive until the router is destroyed or given another one. */
    void setTable (const RouteTable* t) noexcept { current.store (t, std::memory_order_release); }
    const RouteTable* table() const noexcept { return current.load (std::memory_order_acquire); }

    /** MIDI thread. timeSeconds: a steady clock, for double taps. Returns true if a binding
        claimed the message (don't pass it to the plugin). */
    bool handle (const std::uint8_t* bytes, int size, double timeSeconds) noexcept;

    /** Message thread. */
    bool pop (ControlEvent& e) noexcept { return events.pop (e); }

    /** Fills e's control, channel, number and bytes from a MIDI message, if it is one a binding
        could use (note, CC, program change, MMC, start/stop/continue). Any thread; no allocation. */
    static bool identify (const std::uint8_t* bytes, int size, ControlEvent& e) noexcept;

    /** Events dropped because the message thread wasn't keeping up (PANIC still happened). */
    std::uint64_t dropped() const noexcept { return droppedCount.load (std::memory_order_relaxed); }

private:
    void push (const ControlEvent&) noexcept;

    Engine& engine;
    std::atomic<const RouteTable*> current { nullptr };
    SpscQueue<ControlEvent, 512> events;
    std::array<double, RouteTable::maxBindings> lastPress {};
    std::atomic<std::uint64_t> droppedCount { 0 };
};
}
