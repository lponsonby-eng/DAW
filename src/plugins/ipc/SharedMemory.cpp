#include "plugins/ipc/SharedMemory.h"

#include <atomic>
#include <stdexcept>

#if defined(_WIN32)
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
#else
  #include <cerrno>
  #include <cstring>
  #include <ctime>
  #include <fcntl.h>
  #include <semaphore.h>
  #include <sys/mman.h>
  #include <sys/stat.h>
  #include <unistd.h>
#endif

namespace livedaw::ipc
{
namespace
{
#if defined(_WIN32)
    std::wstring widen (const std::string& s) { return std::wstring (s.begin(), s.end()); }  // names are ASCII
    std::string mappingName (const std::string& n) { return "Local\\" + n + "-mem"; }
    std::string eventName (const std::string& n) { return "Local\\" + n + "-sig"; }

    [[noreturn]] void fail (const std::string& what)
    {
        throw std::runtime_error (what + " failed (Windows error " + std::to_string (GetLastError()) + ")");
    }
#else
    std::string posixName (const std::string& n) { return "/" + n; }

    [[noreturn]] void fail (const std::string& what)
    {
        throw std::runtime_error (what + " failed: " + std::strerror (errno));
    }
#endif
}

long currentProcessId() noexcept
{
#if defined(_WIN32)
    return static_cast<long> (GetCurrentProcessId());
#else
    return static_cast<long> (getpid());
#endif
}

std::string uniqueName (const std::string& purpose)
{
    static std::atomic<int> counter { 0 };
    return "livedaw-" + std::to_string (currentProcessId()) + "-" + std::to_string (++counter) + "-" + purpose;
}

// ---------------------------------------------------------------------------------------------
SharedMemory::SharedMemory (std::string n, std::size_t size, bool owner)
    : bytes (size), shmName (std::move (n)), isOwner (owner)
{
#if defined(_WIN32)
    const auto wname = widen (mappingName (shmName));
    HANDLE h = nullptr;
    if (owner)
    {
        const auto size64 = static_cast<unsigned long long> (size);
        h = CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                static_cast<DWORD> (size64 >> 32), static_cast<DWORD> (size64 & 0xffffffffu), wname.c_str());
        if (h != nullptr && GetLastError() == ERROR_ALREADY_EXISTS)
        {
            CloseHandle (h);
            throw std::runtime_error ("shared memory " + shmName + " already exists");
        }
    }
    else
    {
        h = OpenFileMappingW (FILE_MAP_ALL_ACCESS, FALSE, wname.c_str());
    }
    if (h == nullptr)
        fail ("opening shared memory " + shmName);
    address = MapViewOfFile (h, FILE_MAP_ALL_ACCESS, 0, 0, size);
    if (address == nullptr)
    {
        CloseHandle (h);
        fail ("mapping shared memory " + shmName);
    }
    handle = h;
#else
    const auto pname = posixName (shmName);
    const int fd = owner ? shm_open (pname.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600)
                         : shm_open (pname.c_str(), O_RDWR, 0600);
    if (fd < 0)
        fail ("opening shared memory " + shmName);
    if (owner && ftruncate (fd, static_cast<off_t> (size)) != 0)
    {
        close (fd);
        shm_unlink (pname.c_str());
        fail ("sizing shared memory " + shmName);
    }
    void* p = mmap (nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close (fd);
    if (p == MAP_FAILED)
    {
        if (owner)
            shm_unlink (pname.c_str());
        fail ("mapping shared memory " + shmName);
    }
    address = p;
#endif
}

SharedMemory::~SharedMemory()
{
#if defined(_WIN32)
    if (address != nullptr)
        UnmapViewOfFile (address);
    if (handle != nullptr)
        CloseHandle (static_cast<HANDLE> (handle));
#else
    if (address != nullptr)
        munmap (address, bytes);
    if (isOwner)
        shm_unlink (posixName (shmName).c_str());
#endif
}

std::unique_ptr<SharedMemory> SharedMemory::create (const std::string& name, std::size_t size)
{
    return std::unique_ptr<SharedMemory> (new SharedMemory (name, size, true));
}

std::unique_ptr<SharedMemory> SharedMemory::open (const std::string& name, std::size_t size)
{
    return std::unique_ptr<SharedMemory> (new SharedMemory (name, size, false));
}

// ---------------------------------------------------------------------------------------------
WakeSignal::WakeSignal (std::string n, bool owner) : sigName (std::move (n)), isOwner (owner)
{
#if defined(_WIN32)
    const auto wname = widen (eventName (sigName));
    HANDLE h = owner ? CreateEventW (nullptr, FALSE /* auto-reset */, FALSE, wname.c_str())
                     : OpenEventW (EVENT_MODIFY_STATE | SYNCHRONIZE, FALSE, wname.c_str());
    if (h == nullptr)
        fail ("opening wake signal " + sigName);
    handle = h;
#else
    const auto pname = posixName (sigName);
    sem_t* s = owner ? sem_open (pname.c_str(), O_CREAT | O_EXCL, 0600, 0u)
                     : sem_open (pname.c_str(), 0);
    if (s == SEM_FAILED)
        fail ("opening wake signal " + sigName);
    handle = s;
#endif
}

WakeSignal::~WakeSignal()
{
#if defined(_WIN32)
    if (handle != nullptr)
        CloseHandle (static_cast<HANDLE> (handle));
#else
    if (handle != nullptr)
        sem_close (static_cast<sem_t*> (handle));
    if (isOwner)
        sem_unlink (posixName (sigName).c_str());
#endif
}

std::unique_ptr<WakeSignal> WakeSignal::create (const std::string& name)
{
    return std::unique_ptr<WakeSignal> (new WakeSignal (name, true));
}

std::unique_ptr<WakeSignal> WakeSignal::open (const std::string& name)
{
    return std::unique_ptr<WakeSignal> (new WakeSignal (name, false));
}

void WakeSignal::post() noexcept
{
#if defined(_WIN32)
    SetEvent (static_cast<HANDLE> (handle));
#else
    sem_post (static_cast<sem_t*> (handle));
#endif
}

bool WakeSignal::wait (int timeoutMs) noexcept
{
#if defined(_WIN32)
    return WaitForSingleObject (static_cast<HANDLE> (handle), static_cast<DWORD> (timeoutMs)) == WAIT_OBJECT_0;
#else
    auto* s = static_cast<sem_t*> (handle);
    timespec deadline {};
    clock_gettime (CLOCK_REALTIME, &deadline);
    deadline.tv_sec += timeoutMs / 1000;
    deadline.tv_nsec += static_cast<long> (timeoutMs % 1000) * 1'000'000L;
    if (deadline.tv_nsec >= 1'000'000'000L)
    {
        deadline.tv_sec += 1;
        deadline.tv_nsec -= 1'000'000'000L;
    }
    while (sem_timedwait (s, &deadline) != 0)
        if (errno != EINTR)
            return false;
    return true;
#endif
}
}
