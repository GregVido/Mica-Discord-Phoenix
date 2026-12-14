#pragma once

#include "Profile.h"
#include "PhoenixLayout.h"

#include <functional>

namespace mica {

using RenderStatus = std::function<void(std::wstring_view)>;
void RunPhoenix(std::filesystem::path const& executable, bool native, Profile const& initial,
                LiveProfile& live, RenderStatus const& status);
void AttachPhoenix(unsigned long pid, std::filesystem::path const& executable, PhoenixLayout const& layout,
                   Profile const& initial, LiveProfile& live, RenderStatus const& status);

}
