#pragma once

#include <windows.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace mica {

struct BackdropSample {
    uint32_t width{}, height{}, clientWidth{}, clientHeight{};
    std::vector<uint8_t> bgra;
    uint64_t sampledAt{};
    ~BackdropSample() { if (!bgra.empty()) SecureZeroMemory(bgra.data(), bgra.size()); }
};

// Construct on the background worker only while the user has enabled
// sampling. Destroy it as soon as the worker no longer needs live frames.
class ProfileBackdrop {
public:
    ProfileBackdrop(HWND window, DWORD expectedPid);
    ~ProfileBackdrop();
    ProfileBackdrop(ProfileBackdrop const&) = delete;
    ProfileBackdrop& operator=(ProfileBackdrop const&) = delete;

    void Poll();
    std::shared_ptr<BackdropSample const> Latest() const;

private:
    struct State;
    std::unique_ptr<State> state;
};

}
