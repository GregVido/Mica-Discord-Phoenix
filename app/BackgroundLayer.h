#pragma once

#include "Profile.h"
#include <windows.h>
#include <algorithm>

namespace mica {

struct BackgroundPlacement {
    float scale, x, y;
};

inline BackgroundPlacement CenterBackground(float imageWidth, float imageHeight, float width, float height)
{
    auto const scale = std::max(width / imageWidth, height / imageHeight);
    return {scale, (width - imageWidth * scale) * .5f, (height - imageHeight * scale) * .5f};
}

class BackgroundLayer {
public:
    BackgroundLayer();
    ~BackgroundLayer();
    void Update(HWND owner, BackgroundStyle const& style);
    bool TakeError();

private:
    struct State;
    std::unique_ptr<State> state;
    bool startupError{};
    ULONGLONG retryAfter{};
};

}
