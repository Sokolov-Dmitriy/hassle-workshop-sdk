#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>
#include "rh_workshop_sdk.hpp"
#include "sample_logic.hpp"

TEST_CASE("FormatGreeting produces valid JSON") {
    CHECK(wsplugin::FormatGreeting("Dima", 1) == "{\"nick\":\"Dima\",\"server\":1}");
    CHECK(wsplugin::FormatGreeting("", 0) == "{\"nick\":\"Player\",\"server\":0}");
}

TEST_CASE("C++ SDK wrapper basics work without host") {
    ws::Host emptyHost;
    CHECK(!emptyHost);
    CHECK(emptyHost.chat_post("hi") == WS_ERR_UNSUPPORTED);
    CHECK(ws::JsEscape("a'b\"\\c\n") == "a\\'b\\\"\\\\c\\n");

    ws::Scope scope;
    CHECK(scope.empty());
    CHECK(scope.task_post(emptyHost, []() {}) == WS_ERR_UNSUPPORTED);
}
