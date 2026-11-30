#pragma once

#include "screen/iframescreen.h"
#include "screen/ipixelsource.h"
#include "screen/iscreen.h"
#include <memory>

class IGuiScreen : public virtual IScreen,
                   public virtual IPixelSource,
                   public IFrameScreen {
public:
    virtual void fontSize(int fontSize) = 0;

    virtual void resize(int width, int height) = 0;

    virtual size_t width() const = 0;
    virtual size_t height() const = 0;
};

std::unique_ptr<IGuiScreen> createGuiScreen();
