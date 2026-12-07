// Helper process for the IPC tests: opens the shared memory and wake signal named on the
// command line, reads a number at offset 0, writes it plus one at offset 8, then posts.
#include "plugins/ipc/SharedMemory.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>

int main (int argc, char** argv)
{
    if (argc != 2)
        return 2;
    try
    {
        auto memory = livedaw::ipc::SharedMemory::open (argv[1], 64);
        auto signal = livedaw::ipc::WakeSignal::open (argv[1]);
        std::uint64_t value = 0;
        std::memcpy (&value, memory->data(), sizeof value);
        ++value;
        std::memcpy (static_cast<char*> (memory->data()) + 8, &value, sizeof value);
        signal->post();
        return 0;
    }
    catch (const std::exception& e)
    {
        std::fprintf (stderr, "ipc peer: %s\n", e.what());
        return 1;
    }
}
