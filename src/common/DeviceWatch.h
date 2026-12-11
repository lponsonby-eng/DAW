#pragma once

#include <cstdint>

namespace livedaw
{
/**
 * Notices when the audio interface stops delivering blocks, and paces the reconnect attempts
 * (docs/phase11-gig-safety.md). Message thread; no JUCE, so tests can drive it with a fake clock.
 * The app calls update() about every 100 ms and does what the returned Actions say.
 */
class DeviceWatch
{
public:
    static constexpr double lostAfterMs = 500.0;     // no blocks this long while a device should run: lost
    static constexpr double retryEveryMs = 1000.0;   // reconnect attempts
    static constexpr double planBAfterMs = 10000.0;  // offer another device
    static constexpr double backShownMs = 5000.0;    // "Audio back after ..." stays this long

    enum class State { idle, running, lost, back };

    struct Input
    {
        double nowMs = 0.0;
        bool deviceWanted = false;  // a device is chosen, and the user isn't changing it in Audio settings
        bool deviceOpen = false;    // the device manager has it open and playing
        std::uint64_t blocks = 0;   // the engine's block counter
        bool driverError = false;   // the driver reported an error since the last update
    };

    struct Actions
    {
        bool stopTransport = false;  // just lost: stop, and release held notes
        bool tryReopen = false;      // try to open the saved device again now
    };

    Actions update (const Input&);

    State state() const noexcept { return current; }
    /** Lost for this long (0 unless lost). */
    double lostForMs (double nowMs) const noexcept { return current == State::lost ? nowMs - lostAt : 0.0; }
    bool offerPlanB (double nowMs) const noexcept { return current == State::lost && nowMs - lostAt >= planBAfterMs; }
    /** How long the last outage lasted. */
    double lastOutageMs() const noexcept { return outageMs; }
    int outages() const noexcept { return outageCount; }

private:
    State current = State::idle;
    std::uint64_t lastBlocks = 0;
    double lastBlockAt = 0.0, lostAt = 0.0, nextRetryAt = 0.0, backAt = 0.0, outageMs = 0.0;
    int outageCount = 0;
};
}
