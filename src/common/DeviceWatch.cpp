#include "common/DeviceWatch.h"

namespace livedaw
{
DeviceWatch::Actions DeviceWatch::update (const Input& in)
{
    Actions a;
    const bool flowing = in.blocks != lastBlocks;
    lastBlocks = in.blocks;

    if (! in.deviceWanted)
    {
        // No device chosen, or the user is changing it: nothing to watch. (A lost device stays
        // lost while the user picks another; the watch restarts once they close the dialog.)
        if (current != State::lost)
            current = State::idle;
        lastBlockAt = in.nowMs;
        return a;
    }

    switch (current)
    {
        case State::idle:
            current = State::running;
            lastBlockAt = in.nowMs;
            break;

        case State::back:
            if (in.nowMs - backAt >= backShownMs)
                current = State::running;
            [[fallthrough]];
        case State::running:
            if (flowing)
                lastBlockAt = in.nowMs;
            if (in.driverError || ! in.deviceOpen || in.nowMs - lastBlockAt >= lostAfterMs)
            {
                current = State::lost;
                lostAt = in.nowMs;
                nextRetryAt = in.nowMs + retryEveryMs;
                a.stopTransport = true;
            }
            break;

        case State::lost:
            if (flowing && in.deviceOpen)
            {
                current = State::back;
                backAt = in.nowMs;
                lastBlockAt = in.nowMs;
                outageMs = in.nowMs - lostAt;
                ++outageCount;
            }
            else if (in.nowMs >= nextRetryAt)
            {
                a.tryReopen = true;
                nextRetryAt = in.nowMs + retryEveryMs;
            }
            break;
    }
    return a;
}
}
