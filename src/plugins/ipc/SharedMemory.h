#pragma once

#include <cstddef>
#include <memory>
#include <string>

namespace livedaw::ipc
{
/** A named block of memory shared between processes.
    The creator owns the name: when it is destroyed the name goes away (on Linux); openers just unmap.
    Creating and opening may throw std::runtime_error. Never do either on the audio thread. */
class SharedMemory
{
public:
    static std::unique_ptr<SharedMemory> create (const std::string& name, std::size_t size);
    static std::unique_ptr<SharedMemory> open (const std::string& name, std::size_t size);
    ~SharedMemory();

    void* data() const noexcept { return address; }
    std::size_t size() const noexcept { return bytes; }
    const std::string& name() const noexcept { return shmName; }

    SharedMemory (const SharedMemory&) = delete;
    SharedMemory& operator= (const SharedMemory&) = delete;

private:
    SharedMemory (std::string name, std::size_t size, bool owner);
    void* address = nullptr;
    std::size_t bytes = 0;
    std::string shmName;
    bool isOwner = false;
    void* handle = nullptr;  // Windows mapping handle
};

/** A cross-process wake-up: one side posts, the other waits.
    post() is safe on the audio thread: it never blocks or allocates. */
class WakeSignal
{
public:
    static std::unique_ptr<WakeSignal> create (const std::string& name);
    static std::unique_ptr<WakeSignal> open (const std::string& name);
    ~WakeSignal();

    void post() noexcept;
    /** Returns true if woken by post(), false on timeout. */
    bool wait (int timeoutMs) noexcept;

    WakeSignal (const WakeSignal&) = delete;
    WakeSignal& operator= (const WakeSignal&) = delete;

private:
    WakeSignal (std::string name, bool owner);
    std::string sigName;
    bool isOwner = false;
    void* handle = nullptr;
};

/** A name that is unique to this process and call, e.g. "livedaw-1234-7-slot". Plain letters, digits and dashes. */
std::string uniqueName (const std::string& purpose);

/** This process's id. */
long currentProcessId() noexcept;
}
