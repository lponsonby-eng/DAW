#include "sync/ClockSender.h"

#include <chrono>
#include <deque>
#include <utility>

#if defined(_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <timeapi.h>
#endif

namespace livedaw::sync
{
namespace
{
std::int64_t nowNanos()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds> (std::chrono::steady_clock::now().time_since_epoch()).count();
}
}

ClockSender::ClockSender (Pop p, Send s) : pop (std::move (p)), send (std::move (s)) {}

ClockSender::~ClockSender() { stop(); }

void ClockSender::start()
{
    if (thread.joinable())
        return;
    stopping.store (false);
    thread = std::thread ([this] { run(); });
}

void ClockSender::stop()
{
    stopping.store (true);
    if (thread.joinable())
        thread.join();
}

void ClockSender::run()
{
#if defined(_WIN32)
    timeBeginPeriod (1);  // 1 ms sleeps, not 15.6 ms: a clock every ~21 ms at 120 BPM needs it
    SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
#endif
    struct Pending
    {
        std::uint8_t status;
        std::int64_t nanos;
    };
    std::deque<Pending> pending;
    while (! stopping.load())
    {
        std::uint8_t status = 0;
        std::int64_t nanos = 0;
        while (pending.size() < 4096 && pop (status, nanos))
            pending.push_back ({ status, nanos });
        const auto now = nowNanos();
        const auto lag = delay.load();
        while (! pending.empty() && pending.front().nanos + lag <= now)
        {
            send (pending.front().status);
            sentCount.fetch_add (1);
            pending.pop_front();
        }
        // Wake for the next message, or within a millisecond to take new ones.
        auto wait = std::chrono::nanoseconds (1000000);
        if (! pending.empty())
            wait = std::min (wait, std::chrono::nanoseconds (std::max<std::int64_t> (0, pending.front().nanos + lag - now)));
        if (wait.count() > 0)
            std::this_thread::sleep_for (wait);
    }
#if defined(_WIN32)
    timeEndPeriod (1);
#endif
}
}
