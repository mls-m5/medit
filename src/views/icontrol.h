#pragma once

#include "keys/ikeysink.h"
#include "meditfwd.h"
#include "views/iview.h"

/// A view that takes keys: what a popup or a form holds.
class IControl : public virtual IView, public virtual IKeySink {
public:
    /// The editor that text is typed into, if any. Editor commands work on
    /// the window's current editor, so the window asks for this (see
    /// MainWindow::currentEditor).
    virtual Editor *currentEditor() {
        return nullptr;
    }
};
