#pragma once

#include "PhoenixScene.h"
#include "ProfileBackdrop.h"
#include <windows.h>
#include <algorithm>

namespace mica {

struct BackgroundPlacement {
    float scale, x, y;
};

inline BackgroundPlacement CenterBackground(float imageWidth, float imageHeight, float width, float height,
                                            BackgroundStyle const& style = {})
{
    // Positions refer to the spare image area. Both extremes still cover
    // the whole window, including after a resize or aspect ratio change.
    auto const zoom = std::clamp(style.zoom, 100u, 300u) / 100.f;
    auto const scale = std::max(width / imageWidth, height / imageHeight) * zoom;
    return {scale, std::min(0.f, width - imageWidth * scale) * (std::min(style.positionX, 100u) / 100.f),
                   std::min(0.f, height - imageHeight * scale) * (std::min(style.positionY, 100u) / 100.f)};
}

class BackgroundLayer {
public:
    BackgroundLayer();
    ~BackgroundLayer();
    void Update(HWND owner, Profile const& profile, std::span<BlurRegion const> regions, DWORD pid);
    std::shared_ptr<BackdropSample const> Sample() const;
    bool TakeCaptureError();
    bool TakeError();

private:
    struct State;
    std::unique_ptr<State> state;
    bool startupError{}, captureStartupError{};
    ULONGLONG retryAfter{};
};

}
