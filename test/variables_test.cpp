#include "files/variables.h"
#include "mls-unit-test/unittest.h"
#include <string>

TEST_SUIT_BEGIN(Variables)

TEST_CASE("known variables are replaced, nested ones too") {
    auto vars = Variables{};
    vars.set("PROJECT_DIR", "/p");
    vars.set("CONFIGURATION", "default");
    vars.set("BUILD_DIR", "${PROJECT_DIR}/build/${CONFIGURATION}");
    auto error = std::string{};
    EXPECT_EQ(vars.expand("cmake --build \"${BUILD_DIR}\" -j", error),
              "cmake --build \"/p/build/default\" -j");
    EXPECT_EQ(error, "");
    EXPECT_EQ(vars.value("BUILD_DIR", error), "/p/build/default");
}

TEST_CASE("unknown names, $NAME and unclosed braces are left for the shell") {
    auto vars = Variables{};
    vars.set("A", "a");
    auto error = std::string{};
    EXPECT_EQ(vars.expand("$A ${HOME} ${A} $1 ${A", error),
              "$A ${HOME} a $1 ${A");
    EXPECT_EQ(error, "");
}

TEST_CASE("$${ is a literal ${, and is not expanded") {
    auto vars = Variables{};
    vars.set("A", "a");
    auto error = std::string{};
    EXPECT_EQ(vars.expand("$${A} ${A}", error), "${A} a");
}

TEST_CASE("a cycle is an error and gives nothing") {
    auto vars = Variables{};
    vars.set("A", "${B}");
    vars.set("B", "x${A}");
    auto error = std::string{};
    EXPECT_EQ(vars.expand("run ${A}", error), "");
    EXPECT_EQ(error, "${A} refers to itself");
}

TEST_CASE("too deep nesting is an error") {
    auto vars = Variables{};
    for (size_t i = 0; i < 20; ++i) {
        auto name = std::string{"V"};
        name += std::to_string(i);
        auto value = std::string{"${V"};
        value += std::to_string(i + 1);
        value += '}';
        vars.set(std::move(name), std::move(value));
    }
    auto error = std::string{};
    EXPECT_EQ(vars.expand("${V0}", error), "");
    EXPECT_NE(error, "");
}

TEST_CASE("a relative path is relative to the base") {
    auto vars = Variables{};
    vars.set("BUILD_DIR", "build/default");
    auto error = std::string{};
    EXPECT_EQ(vars.expandPath("${BUILD_DIR}/test", "/p", error).string(),
              "/p/build/default/test");
    EXPECT_EQ(vars.expandPath("/abs/${BUILD_DIR}", "/p", error).string(),
              "/abs/build/default");
    EXPECT_EQ(vars.expandPath("", "/p", error).string(), "");
}

TEST_CASE("unknown names are listed once") {
    auto vars = Variables{};
    vars.set("BUILD_DIR", "b");
    const auto names =
        vars.unknownNames("${BUIDL_DIR} ${BUILD_DIR} ${BUIDL_DIR}");
    EXPECT_EQ(names.size(), 1);
    EXPECT_EQ(names.front(), "BUIDL_DIR");
}

TEST_SUIT_END
