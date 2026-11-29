#include "mls-unit-test/unittest.h"
#include "plugin/gdbdebugger.h"

TEST_SUIT_BEGIN(GdbDebugger)

TEST_CASE("the debugged program does not read gdb's command pipe") {
    EXPECT_EQ(gdbArguments(""), "set args < /dev/null");
    EXPECT_EQ(gdbArguments("--cli a.txt"), "set args --cli a.txt < /dev/null");
}

TEST_CASE("breakpoints are read from info b, also before the program is "
          "loaded") {
    const auto set = parseBreakpointLine(
        R"(~"1       breakpoint     keep y   0x0000000000001141 in main() at p.cpp:3\n")");
    ASSERT_EQ(set.has_value(), true);
    EXPECT_EQ(set->breakpointNumber, 1);
    EXPECT_EQ(set->filePath, "p.cpp");
    EXPECT_EQ(set->lineNumber, 2u); // medit counts from 0
    EXPECT_EQ(set->functionSignature, "main()");

    const auto pending = parseBreakpointLine(
        R"(~"2       breakpoint     keep y   <PENDING>  /src/p.cpp:7\n")");
    ASSERT_EQ(pending.has_value(), true);
    EXPECT_EQ(pending->breakpointNumber, 2);
    EXPECT_EQ(pending->filePath, "/src/p.cpp");
    EXPECT_EQ(pending->lineNumber, 6u);

    EXPECT_EQ(parseBreakpointLine(R"(~"3\t    int x = 1;\n")").has_value(),
              false);
}

TEST_SUIT_END
