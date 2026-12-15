#pragma once

#include "Profile.h"
#include "PhoenixLayout.h"

#include <functional>

namespace mica {

enum class RenderPhase { Pending, Native, WindowOnly };
struct RenderStatus {
    std::function<void(std::wstring_view, RenderPhase)> report;
    void operator()(std::wstring_view message, RenderPhase phase = RenderPhase::Pending) const { report(message, phase); }
};
struct HandoffRecovery {
    std::function<bool()> canRestart;
    std::function<bool()> quitInTray;
    bool closing{};
};
void RunPhoenix(std::filesystem::path const& executable, bool native, Profile const& initial,
                LiveProfile& live, RenderStatus const& status);
void AttachPhoenix(unsigned long pid, std::filesystem::path const& executable, PhoenixLayout const& layout,
                   Profile const& initial, LiveProfile& live, RenderStatus const& status, HandoffRecovery* handoff);

}
