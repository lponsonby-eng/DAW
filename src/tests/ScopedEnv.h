#pragma once

#include <cstdlib>

namespace livedaw::test
{
/** Sets an environment variable for the life of the object (the test CLAP synth and the host
    processes started meanwhile read it), then clears it. */
class ScopedEnv
{
public:
    ScopedEnv (const char* n, const char* value) : name (n)
    {
#if defined(_WIN32)
        _putenv_s (name, value);
#else
        setenv (name, value, 1);
#endif
    }
    ~ScopedEnv()
    {
#if defined(_WIN32)
        _putenv_s (name, "");
#else
        unsetenv (name);
#endif
    }
    ScopedEnv (const ScopedEnv&) = delete;
    ScopedEnv& operator= (const ScopedEnv&) = delete;

private:
    const char* name;
};
}
