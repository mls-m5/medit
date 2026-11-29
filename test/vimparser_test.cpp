#include "mls-unit-test/unittest.h"
#include "modes/vim/vimparser.h"
#include <string>
#include <string_view>

namespace vim_parser_test {

/// Types `keys` (text, with <esc> for Escape); the statuses after each key
/// except the last are NeedMore, the last one's status is returned.
vim::Parser::Status type(vim::Parser &parser, std::string_view keys) {
    auto status = vim::Parser::Status::NeedMore;
    for (size_t i = 0; i < keys.size(); ++i) {
        if (keys.substr(i).starts_with("<esc>")) {
            status = parser.key(KeyEvent{Key::Escape});
            i += 4;
            continue;
        }
        status = parser.key(KeyEvent{Key::Text, keys[i]});
        if (i + 1 < keys.size() && status != vim::Parser::Status::NeedMore) {
            return status; // Done or invalid before the end.
        }
    }
    return status;
}

vim::Parsed parse(std::string_view keys,
                  vim::ParseMode mode = vim::ParseMode::Normal) {
    auto parser = vim::Parser{mode};
    if (type(parser, keys) != vim::Parser::Status::Done) {
        throw std::runtime_error{"not a command: " + std::string{keys}};
    }
    return parser.result();
}

bool isInvalid(std::string_view keys,
               vim::ParseMode mode = vim::ParseMode::Normal) {
    auto parser = vim::Parser{mode};
    return type(parser, keys) == vim::Parser::Status::Invalid;
}

} // namespace vim_parser_test

TEST_SUIT_BEGIN(VimParser)

using namespace vim_parser_test;

TEST_CASE("motions, with counts, and 0 as a motion or a digit") {
    EXPECT_EQ(parse("w").motion, "w");
    EXPECT_EQ(parse("w").count, 0);
    EXPECT_EQ(parse("3w").count, 3);
    EXPECT_EQ(parse("0").motion, "0");
    EXPECT_EQ(parse("10j").count, 10);
    EXPECT_EQ(parse("10j").motion, "j");
    EXPECT_EQ(parse("gg").motion, "gg");
    EXPECT_EQ(parse("ge").motion, "ge");
    EXPECT_EQ(parse("fx").motion, "f");
    EXPECT_EQ(static_cast<char>(parse("fx").argument), 'x');
    EXPECT_EQ(parse("Ta").motion, "T");
}

TEST_CASE("operators take a motion, an object, or themselves") {
    auto dw = parse("dw");
    EXPECT_EQ(dw.op, "d");
    EXPECT_EQ(dw.motion, "w");
    EXPECT_FALSE(dw.doubled);

    auto dd = parse("dd");
    EXPECT_EQ(dd.op, "d");
    EXPECT_TRUE(dd.doubled);
    EXPECT_TRUE(parse(">>").doubled);
    EXPECT_TRUE(parse("gUU").doubled);
    EXPECT_TRUE(parse("gUgU").doubled);
    EXPECT_EQ(parse("gUw").op, "gU");

    auto ciw = parse("ciw");
    EXPECT_EQ(ciw.op, "c");
    EXPECT_EQ(ciw.motion, "iw");
    EXPECT_TRUE(ciw.isObject);
    EXPECT_EQ(parse("da)").motion, "a("); // ) is the same object as (
    EXPECT_EQ(parse("dib").motion, "i(");
    EXPECT_EQ(parse("ci\"").motion, "i\"");

    auto dfo = parse("dfo");
    EXPECT_EQ(dfo.motion, "f");
    EXPECT_EQ(static_cast<char>(dfo.argument), 'o');
    EXPECT_EQ(parse("dgg").motion, "gg");
}

TEST_CASE("counts before and after the operator multiply") {
    EXPECT_EQ(parse("2d3w").count, 6);
    EXPECT_EQ(parse("d3w").count, 3);
    EXPECT_EQ(parse("4dd").count, 4);
    EXPECT_EQ(parse("d2d").count, 2);
    // 0 after the operator is the motion, also with a count before it.
    EXPECT_EQ(parse("2d0").motion, "0");
    EXPECT_EQ(parse("2d0").count, 2);
    EXPECT_EQ(parse("d10w").count, 10);
}

TEST_CASE("registers, commands and commands with a character") {
    auto yank = parse("\"a3yy");
    EXPECT_EQ(static_cast<char>(yank.reg), 'a');
    EXPECT_EQ(yank.count, 3);
    EXPECT_TRUE(yank.doubled);
    EXPECT_EQ(parse("\"+p").command, "p");
    EXPECT_EQ(parse("x").command, "x");
    EXPECT_EQ(parse("5x").count, 5);
    EXPECT_EQ(parse(".").command, ".");
    EXPECT_EQ(parse("gv").command, "gv");
    auto rx = parse("rx");
    EXPECT_EQ(rx.command, "r");
    EXPECT_EQ(static_cast<char>(rx.argument), 'x');
    EXPECT_EQ(parse("ma").command, "m");
    EXPECT_EQ(parse("<esc>").command, "<esc>");
}

TEST_CASE("special keys are motions and commands") {
    auto parser = vim::Parser{};
    EXPECT_TRUE(parser.key(KeyEvent{Key::Left}) == vim::Parser::Status::Done);
    EXPECT_EQ(parser.result().motion, "h");
    EXPECT_TRUE(parser.key(KeyEvent{Key::Text, 'd'}) ==
                vim::Parser::Status::NeedMore);
    EXPECT_TRUE(parser.key(KeyEvent{Key::Down}) == vim::Parser::Status::Done);
    EXPECT_EQ(parser.result().op, "d");
    EXPECT_EQ(parser.result().motion, "j");
    EXPECT_TRUE(
        parser.key(KeyEvent{Key::KeyCombination, 'Q', Modifiers::Ctrl}) ==
        vim::Parser::Status::Done);
    EXPECT_EQ(parser.result().command, "<C-q>");
}

TEST_CASE("what is not a command is invalid, Escape cancels") {
    EXPECT_TRUE(isInvalid("dx")); // An operator wants a motion
    EXPECT_TRUE(isInvalid("dZ"));
    EXPECT_TRUE(isInvalid("Z"));
    EXPECT_TRUE(isInvalid("d<esc>"));
    EXPECT_TRUE(isInvalid("3<esc>"));
    EXPECT_TRUE(isInvalid("diZ")); // Not an object
    // After it, the parser starts over.
    auto parser = vim::Parser{};
    type(parser, "dZ");
    EXPECT_TRUE(type(parser, "w") == vim::Parser::Status::Done);
    EXPECT_EQ(parser.result().op, "");
}

TEST_CASE("in visual mode operators act at once, and i/a are objects") {
    using vim::ParseMode;
    EXPECT_EQ(parse("d", ParseMode::Visual).command, "d");
    EXPECT_EQ(parse(">", ParseMode::Visual).command, ">");
    EXPECT_EQ(parse("U", ParseMode::Visual).command, "U");
    EXPECT_EQ(parse("gU", ParseMode::Visual).command, "gU");
    EXPECT_EQ(parse("iw", ParseMode::Visual).motion, "iw");
    EXPECT_EQ(parse("3w", ParseMode::Visual).motion, "w");
    EXPECT_EQ(parse("o", ParseMode::Visual).command, "o");
    EXPECT_EQ(parse("rx", ParseMode::Visual).command, "r");
}

TEST_CASE("what is typed so far, and the motions' kinds") {
    auto parser = vim::Parser{};
    type(parser, "\"a2d");
    EXPECT_EQ(parser.pending(), "\"a2d");
    EXPECT_TRUE(vim::motionKind("j") == vim::MotionKind::Linewise);
    EXPECT_TRUE(vim::motionKind("gg") == vim::MotionKind::Linewise);
    EXPECT_TRUE(vim::motionKind("e") == vim::MotionKind::Inclusive);
    EXPECT_TRUE(vim::motionKind("$") == vim::MotionKind::Inclusive);
    EXPECT_TRUE(vim::motionKind("f") == vim::MotionKind::Inclusive);
    EXPECT_TRUE(vim::motionKind("w") == vim::MotionKind::Exclusive);
    EXPECT_TRUE(vim::motionKind("ip") == vim::MotionKind::Linewise);
    EXPECT_TRUE(vim::motionKind("iw") == vim::MotionKind::Inclusive);
}

TEST_SUIT_END
