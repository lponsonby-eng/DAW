#include <catch2/catch_test_macros.hpp>

#include "RealtimeGuard.h"
#include "engine/Realtime.h"
#include "plugins/ipc/SharedMemory.h"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <thread>

using namespace livedaw;

TEST_CASE ("shared memory is visible through a second mapping", "[ipc]")
{
    const auto name = ipc::uniqueName ("test");
    auto a = ipc::SharedMemory::create (name, 4096);
    auto b = ipc::SharedMemory::open (name, 4096);
    std::memcpy (a->data(), "hello", 6);
    CHECK (std::strcmp (static_cast<const char*> (b->data()), "hello") == 0);
}

TEST_CASE ("creating a name twice fails, opening a missing name fails", "[ipc]")
{
    const auto name = ipc::uniqueName ("test");
    auto a = ipc::SharedMemory::create (name, 64);
    CHECK_THROWS_AS (ipc::SharedMemory::create (name, 64), std::runtime_error);
    CHECK_THROWS_AS (ipc::SharedMemory::open (ipc::uniqueName ("missing"), 64), std::runtime_error);
    CHECK_THROWS_AS (ipc::WakeSignal::open (ipc::uniqueName ("missing")), std::runtime_error);
}

TEST_CASE ("wake signal times out, then wakes a waiting thread", "[ipc]")
{
    const auto name = ipc::uniqueName ("test");
    auto signal = ipc::WakeSignal::create (name);
    auto other = ipc::WakeSignal::open (name);

    CHECK_FALSE (signal->wait (10));

    std::thread poster ([&] {
        std::this_thread::sleep_for (std::chrono::milliseconds (20));
        other->post();
    });
    CHECK (signal->wait (2000));
    poster.join();
}

TEST_CASE ("posting a wake signal is real-time safe", "[ipc][realtime]")
{
    auto signal = ipc::WakeSignal::create (ipc::uniqueName ("test"));
    test::resetRealtimeViolations();
    {
        rt::ScopedAudioThread audio;
        for (int i = 0; i < 100; ++i)
            signal->post();
    }
    CHECK_FALSE (test::realtimeViolations().any());
}

TEST_CASE ("another process can read, write and wake us", "[ipc]")
{
    const auto name = ipc::uniqueName ("peer");
    auto memory = ipc::SharedMemory::create (name, 64);
    auto signal = ipc::WakeSignal::create (name);
    const std::uint64_t sent = 41;
    std::memcpy (memory->data(), &sent, sizeof sent);

    const std::string command = std::string (LIVEDAW_IPC_PEER) + " " + name;
    REQUIRE (std::system (command.c_str()) == 0);

    CHECK (signal->wait (2000));
    std::uint64_t received = 0;
    std::memcpy (&received, static_cast<const char*> (memory->data()) + 8, sizeof received);
    CHECK (received == 42);
}
