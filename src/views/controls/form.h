#pragma once

#include "text/fstring.h"
#include "views/controls/control.h"
#include "views/icontrol.h"
#include "views/view.h"
#include <memory>
#include <vector>

/// Rows of a label, a control and a note, under section titles, with the
/// selected row's description and the keys at the bottom:
///
///      Editor
///      tab_width            8                project
///    * vertical_movement    < column >       project
///    ───────────────────────────────────────────────
///      How j and k move.
///      ↑↓ move  ←→ change  Enter edit  Esc close
///
/// The selected row's control gets the keys first; the form moves between
/// rows with the arrows and j/k. Keys neither handle, such as Escape, are
/// left to the window the form is in (see Popup).
class Form : public View, public IControl {
public:
    Form();
    ~Form() override;

    void section(FString title);
    /// @return The row's index, for note() and current().
    size_t add(FString label,
               std::shared_ptr<Control> control,
               FString description = {});

    /// Text after the row's control, for example where the value is from.
    void note(size_t row, FString text);
    /// The description shown below the form while the row is selected.
    void description(size_t row, FString text);
    /// A mark before the label, for example "*" for a changed value.
    void mark(size_t row, FString text);

    /// The keys shown at the bottom.
    void help(FString text) {
        _help = std::move(text);
    }

    size_t current() const {
        return _current;
    }
    /// Selects `row` if it has a control.
    void current(size_t row);
    Control *currentControl() const;

    //! @see IControl
    Editor *currentEditor() override {
        auto control = currentControl();
        return control ? control->currentEditor() : nullptr;
    }

    size_t rows() const {
        return _rows.size();
    }

    //! @see IView
    void draw(IScreen &) override;
    void onResize(size_t, size_t) override {}

    //! @see IKeySink
    bool keyPress(std::shared_ptr<IEnvironment>) override;
    void updateCursor(IScreen &) const override;
    bool mouseDown(int x, int y) override;

private:
    struct Row {
        FString label;
        std::shared_ptr<Control> control; // None for a section title
        FString description;
        FString note;
        FString mark;
    };

    /// The rows above the bottom lines.
    size_t listHeight() const;
    size_t labelColumns() const;
    void move(int direction);
    void select(size_t row);
    void scrollToCurrent();
    void placeControls();

    std::vector<Row> _rows;
    size_t _current = 0;
    size_t _top = 0;
    FString _help;
};
