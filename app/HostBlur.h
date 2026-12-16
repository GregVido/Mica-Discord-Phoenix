#pragma once

#include "PhoenixScene.h"

#include <windows.h>

namespace mica {

// All calls belong to the thread that owns the supplied child window.
class HostBlur {
public:
    explicit HostBlur(HWND child);
    ~HostBlur();
    HostBlur(HostBlur const&) = delete;
    HostBlur& operator=(HostBlur const&) = delete;

    void Update(std::span<BlurRegion const> regions, std::array<uint32_t, AreaCount> const& strengths);
    static void ShutdownForCurrentThread() noexcept;

private:
    struct State;
    std::unique_ptr<State> state;
};

}
