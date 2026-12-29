#pragma once

#include "script/ienvironment.h"
#include "text/fstring.h"
#include "text/position.h"
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class ICompletionSource {
public:
    struct TextEdit {
        /// Position in medit standard (0 is first)
        struct Range {
            Position begin;
            Position end;
        };
        /// What the text replaces; without one, the text goes after the
        /// word typed (or replaces it, see CompleteView)
        std::optional<Range> range;

        std::string text;
    };

    struct CompletionItem {
        std::string name;
        FString description;
        std::string filterText;
        std::string lowerCaseText;
        TextEdit edit;
        /// What it is, in three letters ("fn", "var", "cls"...), or empty
        std::string kind;
        /// Made too when it is chosen, elsewhere in the file (an #include
        /// at the top); each with a range
        std::vector<TextEdit> additionalEdits;
    };

    using CompletionList = std::vector<CompletionItem>;

    using CompleteCallbackT = std::function<void(CompletionList)>;

    virtual ~ICompletionSource() = default;

    virtual void list(std::shared_ptr<IEnvironment>, CompleteCallbackT) = 0;

    virtual bool shouldComplete(std::shared_ptr<IEnvironment>) = 0;

    /// Typing one of these opens the completion (a language server's
    /// triggerCharacters, e.g. ".")
    virtual std::string triggerCharacters(std::shared_ptr<IEnvironment>) {
        return {};
    }

    //! High priority means that it should be selected first
    [[nodiscard]] virtual int priority() = 0;
};
