#include "Updates.h"
#include "Launcher.h"
#include "Version.h"

#include <windows.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Security.Cryptography.Core.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.Web.Http.Headers.h>
#include <winrt/Windows.Web.Http.h>

#include <array>
#include <fstream>
#include <regex>

namespace mica {
namespace {

using namespace winrt;
using namespace Windows::Data::Json;
using namespace Windows::Foundation;
using namespace Windows::Security::Cryptography;
using namespace Windows::Web::Http;

constexpr auto Api = L"https://api.github.com/repos/GregVido/Mica-Discord-Phoenix/releases/latest";
constexpr auto Downloads = L"https://github.com/GregVido/Mica-Discord-Phoenix/releases/download/";
constexpr auto AssetName = L"Mica-Discord-Phoenix-Setup-x64.exe";
constexpr uint32_t MaxInstallerSize = 180 * 1024 * 1024;

std::optional<std::array<unsigned long, 3>> ParseTag(std::wstring const& tag)
{
    static const std::wregex pattern(L"^v([0-9]{1,6})\\.([0-9]{1,6})\\.([0-9]{1,6})$");
    std::wsmatch match;
    if (!std::regex_match(tag, match, pattern)) return std::nullopt;
    return std::array{std::stoul(match[1]), std::stoul(match[2]), std::stoul(match[3])};
}

HttpClient Client()
{
    HttpClient client;
    client.DefaultRequestHeaders().UserAgent().ParseAdd(L"MicaDiscordPhoenix");
    return client;
}

}

std::optional<Update> CheckForUpdate()
{
    auto client = Client();
    client.DefaultRequestHeaders().Accept().ParseAdd(L"application/vnd.github+json");
    auto response = client.GetAsync(Uri(Api)).get();
    if (response.StatusCode() == HttpStatusCode::NotFound) return std::nullopt;
    response.EnsureSuccessStatusCode();
    auto const release = JsonObject::Parse(response.Content().ReadAsStringAsync().get());
    auto const tag = std::wstring(release.GetNamedString(L"tag_name", L""));
    auto const available = ParseTag(tag);
    auto const current = ParseTag(std::wstring(L"v") + Version);
    if (!available || !current || *available <= *current || release.GetNamedBoolean(L"prerelease", false)) return std::nullopt;

    for (auto const& item : release.GetNamedArray(L"assets")) {
        auto const asset = item.GetObject();
        if (asset.GetNamedString(L"name", L"") != AssetName) continue;
        auto const size = asset.GetNamedNumber(L"size", 0);
        auto digest = std::wstring(asset.GetNamedString(L"digest", L""));
        static const std::wregex sha256(L"^sha256:[0-9a-f]{64}$");
        if (!(size > 0 && size <= MaxInstallerSize) || !std::regex_match(digest, sha256)) break;
        return Update{tag, digest.substr(7), static_cast<uint32_t>(size)};
    }
    throw hresult_error(E_FAIL, L"This release has no verified Windows x64 installer.");
}

std::filesystem::path DownloadUpdate(Update const& update)
{
    auto const url = std::wstring(Downloads) + update.tag + L"/" + AssetName;
    auto client = Client();
    auto response = client.GetAsync(Uri(url), HttpCompletionOption::ResponseHeadersRead).get();
    response.EnsureSuccessStatusCode();
    auto const length = response.Content().Headers().ContentLength();
    if (!length || length.Value() != update.size) {
        throw hresult_error(E_FAIL, L"The installer size does not match the published release.");
    }
    auto payload = response.Content().ReadAsBufferAsync().get();
    auto algorithm = Core::HashAlgorithmProvider::OpenAlgorithm(Core::HashAlgorithmNames::Sha256());
    auto const digest = CryptographicBuffer::EncodeToHexString(algorithm.HashData(payload));
    if (payload.Length() != update.size || CompareStringOrdinal(digest.c_str(), -1, update.digest.c_str(), -1, TRUE) != CSTR_EQUAL) {
        throw hresult_error(E_FAIL, L"The installer SHA-256 does not match the published release.");
    }

    auto const downloads = AppData() / L"updates" / update.tag;
    std::filesystem::create_directories(downloads);
    auto const installer = downloads / AssetName;
    auto const pending = downloads / (L"setup-" + std::to_wstring(GetCurrentProcessId()) + L".tmp");
    std::ofstream output(pending, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<char const*>(payload.data()), payload.Length());
    output.close();
    if (!output || !MoveFileExW(pending.c_str(), installer.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::error_code ignored;
        std::filesystem::remove(pending, ignored);
        throw hresult_error(E_FAIL, L"The verified installer could not be saved.");
    }
    return installer;
}

}
