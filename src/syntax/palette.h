#pragma once

#include "meditfwd.h"
#include "syntax/color.h"
#include "syntax/palette.h"
#include "text/formattype.h"
#include <filesystem>
#include <iosfwd>
#include <map>
#include <string_view>

inline const std::string standardFormatName = "text";

struct Style {
    Color color = {255, 255, 255, true};
    Color background;
    FormatType f = 0;

    void setProperty(std::string_view name, Color value) {
        if (name == "foreground") {
            color = value;
        }
        else if (name == "background") {
            background = value;
        }
    }

    void setStandard(Color fg, Color bg) {
        if (!color) {
            color = fg;
        }
        if (!background) {
            background = bg;
        }
    }

    void visit(Archive &arch) {
        arch("c", color);
        arch("b", background);
        arch("f", f);
    }
};

class Palette {
    bool _isChanged = true;

    std::map<std::string, Color> _palette;
    std::map<std::string, Style> _styles;

    void setFormat(IScreen &screen, Style *, size_t index);
    Style *getStyle(const std::string &name);

public:
    Palette();
    Palette(const Palette &) = default;
    Palette(Palette &&) = default;
    Palette &operator=(const Palette &) = default;
    Palette &operator=(Palette &&) = default;

    ~Palette();

    friend std::istream &operator>>(std::istream &stream, Palette &palette) {
        palette.load(stream);
        return stream;
    }

    FormatType format(std::string name) const;
    Color color(std::string_view name) const;
    Color styleColor(std::string_view name) const;

    void color(std::string_view name, Color);

    bool update(IScreen &screen);
    void load(std::filesystem::path);
    void load(std::istream &stream);

    bool isChanged() const {
        return _isChanged;
    }

    /// How many colours other users' cursors cycle through
    static constexpr int userColours = 6;

    enum BasicPalette : FormatType {
        standard = 1,

        identifier,
        statement,
        type,

        comment,
        lineNumbers,

        preprocessor,

        currentLine,
        constant,
        string,

        selection,

        error,
        warning,
        note,

        outside,

        scrollbar,           // The track
        scrollbarThumb,      // The visible part
        scrollbarError,      // Error marks on the track
        scrollbarThumbError, // Error marks on the thumb

        // The sign column (see annotationKind) and annotated lines.
        signError,
        signWarning,
        signNote,
        signBreakpoint,
        signRunning,
        runningLine,   ///< Where the debugger stopped: the whole line
        searchMatch,   ///< A match of the find bar
        searchCurrent, ///< The match the cursor is at
        signAdded,     ///< Lines added since HEAD
        signModified,  ///< Lines changed since HEAD
        signRemoved,   ///< Lines removed since HEAD

        /// Other users of a shared session: their cursors, then their
        /// selections, in `userColours` colours (user id % userColours)
        userCursor,
        userSelection = userCursor + 6,

        /// Styles from here on are free for other uses.
        firstFree = 48,
    };

    void visit(Archive &arch);
    void visit(Archive &arch) const;
};

void visit(Archive &arch, std::map<std::string, Color> &);
void visit(Archive &arch, std::map<std::string, Style> &);
