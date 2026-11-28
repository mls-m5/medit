#pragma once

#include "keys/ikeysink.h"
#include "views/iview.h"

/// A view that takes keys: what a popup, and later a form, holds.
class IControl : public virtual IView, public virtual IKeySink {};
