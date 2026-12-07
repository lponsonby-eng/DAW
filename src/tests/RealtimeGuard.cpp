#include "RealtimeGuard.h"

#include "engine/Realtime.h"

#include <atomic>
#include <cstdlib>
#include <new>

#if defined(__linux__)
 #include <dlfcn.h>
 #include <pthread.h>
#endif

namespace
{
std::atomic<std::uint64_t> allocations { 0 }, deallocations { 0 }, locks { 0 };

void* allocate (std::size_t size)
{
    if (livedaw::rt::isAudioThread())
        allocations.fetch_add (1, std::memory_order_relaxed);
    if (size == 0)
        size = 1;
    if (void* p = std::malloc (size))
        return p;
    throw std::bad_alloc();
}

void* allocateAligned (std::size_t size, std::align_val_t align)
{
    if (livedaw::rt::isAudioThread())
        allocations.fetch_add (1, std::memory_order_relaxed);
    const auto a = static_cast<std::size_t> (align);
    size = (size + a - 1) / a * a;  // aligned_alloc needs a multiple of the alignment
#if defined(_MSC_VER)
    if (void* p = _aligned_malloc (size, a))
#else
    if (void* p = std::aligned_alloc (a, size == 0 ? a : size))
#endif
        return p;
    throw std::bad_alloc();
}

void release (void* p) noexcept
{
    if (p != nullptr && livedaw::rt::isAudioThread())
        deallocations.fetch_add (1, std::memory_order_relaxed);
    std::free (p);
}

void releaseAligned (void* p) noexcept
{
    if (p != nullptr && livedaw::rt::isAudioThread())
        deallocations.fetch_add (1, std::memory_order_relaxed);
#if defined(_MSC_VER)
    _aligned_free (p);
#else
    std::free (p);
#endif
}
}

// --- Global allocator replacements -----------------------------------------
void* operator new (std::size_t n) { return allocate (n); }
void* operator new[] (std::size_t n) { return allocate (n); }
void* operator new (std::size_t n, const std::nothrow_t&) noexcept
{
    try { return allocate (n); } catch (...) { return nullptr; }
}
void* operator new[] (std::size_t n, const std::nothrow_t&) noexcept
{
    try { return allocate (n); } catch (...) { return nullptr; }
}
void* operator new (std::size_t n, std::align_val_t a) { return allocateAligned (n, a); }
void* operator new[] (std::size_t n, std::align_val_t a) { return allocateAligned (n, a); }
void operator delete (void* p) noexcept { release (p); }
void operator delete[] (void* p) noexcept { release (p); }
void operator delete (void* p, std::size_t) noexcept { release (p); }
void operator delete[] (void* p, std::size_t) noexcept { release (p); }
void operator delete (void* p, std::align_val_t) noexcept { releaseAligned (p); }
void operator delete[] (void* p, std::align_val_t) noexcept { releaseAligned (p); }
void operator delete (void* p, std::size_t, std::align_val_t) noexcept { releaseAligned (p); }
void operator delete[] (void* p, std::size_t, std::align_val_t) noexcept { releaseAligned (p); }

// --- Lock detection (Linux): std::mutex ends up in pthread_mutex_lock -------
#if defined(__linux__)
extern "C" int pthread_mutex_lock (pthread_mutex_t* mutex)
{
    using Fn = int (*) (pthread_mutex_t*);
    static Fn real = reinterpret_cast<Fn> (dlsym (RTLD_NEXT, "pthread_mutex_lock"));
    if (livedaw::rt::isAudioThread())
        locks.fetch_add (1, std::memory_order_relaxed);
    return real (mutex);
}
#endif

namespace livedaw::test
{
RealtimeViolations realtimeViolations() noexcept
{
    return { allocations.load(), deallocations.load(), locks.load() };
}

void resetRealtimeViolations() noexcept
{
    allocations = 0;
    deallocations = 0;
    locks = 0;
}

bool lockChecksAvailable() noexcept
{
#if defined(__linux__)
    return true;
#else
    return false;
#endif
}
}
