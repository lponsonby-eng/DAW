#pragma once

#include <string_view>

namespace livedaw
{
/** Version string of this build, e.g. "0.1.0". */
std::string_view buildVersion() noexcept;
}
