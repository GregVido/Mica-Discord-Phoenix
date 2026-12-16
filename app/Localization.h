#pragma once

#include <format>
#include <string>
#include <string_view>

namespace mica::locale {

enum class Preference { System, French, English };

Preference Load() noexcept;
void Save(Preference preference);
bool IsFrench(Preference preference) noexcept;
void Use(Preference preference) noexcept;
bool French() noexcept;
wchar_t const* Tr(wchar_t const* text) noexcept;
std::wstring Message(std::wstring_view text);

template <typename... Args>
std::wstring Format(wchar_t const* text, Args&&... args)
{
    return std::vformat(Tr(text), std::make_wformat_args(args...));
}

}
