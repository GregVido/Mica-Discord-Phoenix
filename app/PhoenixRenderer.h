#pragma once

#include "Profile.h"

#include <functional>

namespace mica {

using RenderStatus = std::function<void(std::wstring_view)>;
void RunPhoenix(std::filesystem::path const& executable, Profile const& initial, LiveProfile& live, RenderStatus const& status);

}
