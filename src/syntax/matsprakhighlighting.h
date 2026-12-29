#pragma once

// Highlighting for matsprak (.msp, https://github.com/mls-m5/matsprak): its
// keywords, the primitive types, type names, calls, numbers with digit
// separators and suffixes, strings, characters and comments (block comments
// nest, as in matsprak's lexer). The tokenizer (matsprakTokens) works on plain
// lines and is tested without a buffer.

#include "syntax/ihighlight.h"
#include "text/formattype.h"
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

struct MatsprakToken {
    size_t line = 0;
    size_t begin = 0; ///< In characters
    size_t end = 0;
    FormatType format = 0; ///< A Palette::BasicPalette
};

/// The tokens worth colouring in `lines`, in order. One char per character:
/// a non-ASCII character is any byte from 0x80 (it is taken as a letter, as
/// matsprak's identifiers may be Unicode).
std::vector<MatsprakToken> matsprakTokens(
    const std::vector<std::string> &lines);

class MatsprakHighlighting : public IHighlight {
public:
    MatsprakHighlighting() = default;
    MatsprakHighlighting(const MatsprakHighlighting &) = delete;
    MatsprakHighlighting(MatsprakHighlighting &&) = delete;
    MatsprakHighlighting &operator=(const MatsprakHighlighting &) = delete;
    MatsprakHighlighting &operator=(MatsprakHighlighting &&) = delete;
    ~MatsprakHighlighting() override = default;

    static bool shouldEnable(const std::filesystem::path &path);

    /// Also used by the language server plugin under its semantic tokens.
    static bool highlightStatic(Buffer &buffer);

    //! @see IHighlight
    bool highlight(Buffer &buffer) override;

    //! @see IHighlight: before the basic highlighting
    int priority() override {
        return 2;
    }
};
