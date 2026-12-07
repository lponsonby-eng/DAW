#include <catch2/catch_test_macros.hpp>

#include "common/BuildInfo.h"

TEST_CASE ("build version is set", "[build]")
{
    const auto version = livedaw::buildVersion();
    REQUIRE_FALSE (version.empty());
    REQUIRE (version.find ('.') != std::string_view::npos);
}
