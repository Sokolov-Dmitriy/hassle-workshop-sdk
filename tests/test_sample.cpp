#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>
#include "sample_logic.hpp"

TEST_CASE("FormatGreeting produces valid JSON") {
    CHECK(wsplugin::FormatGreeting("Dima", 1) == "{\"nick\":\"Dima\",\"server\":1}");
    CHECK(wsplugin::FormatGreeting("", 0) == "{\"nick\":\"Player\",\"server\":0}");
}
