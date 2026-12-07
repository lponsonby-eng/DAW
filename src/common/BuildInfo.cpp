#include "common/BuildInfo.h"

namespace livedaw
{
std::string_view buildVersion() noexcept
{
    return LIVEDAW_VERSION;
}
}
