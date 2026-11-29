#include "mls-unit-test/unittest.h"
#include "plugin/gdbdebugger.h"

TEST_SUIT_BEGIN(GdbDebugger)

TEST_CASE("the debugged program does not read gdb's command pipe") {
    EXPECT_EQ(gdbArguments(""), "set args < /dev/null");
    EXPECT_EQ(gdbArguments("--cli a.txt"), "set args --cli a.txt < /dev/null");
}

TEST_SUIT_END
