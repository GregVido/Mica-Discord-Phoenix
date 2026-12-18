#pragma once

#include "../app/HomeIcon.h"

#include <fstream>

namespace {

void Check(bool, char const*);

void TestHomeDecodeRecovery()
{
    using namespace std::chrono_literals;
    struct Scratch {
        std::filesystem::path root = std::filesystem::temp_directory_path() /
            (L"MicaDiscordPhoenix-home-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
        std::filesystem::path icon;
        Scratch() { Check(std::filesystem::create_directory(root), "Create a fresh icon test directory"); }
        ~Scratch() {
            std::error_code ignore;
            std::filesystem::remove(icon, ignore);
            std::filesystem::remove(root, ignore);
        }
    } scratch;

    mica::HomeIconStyle style{mica::HomeIconMode::Image};
    style.asset.fill(L'a');
    scratch.icon = mica::IconAssetPath(scratch.root, style);
    auto const writeIcon = [&] {
        // A single red pixel, with no animation timer.
        constexpr uint8_t bytes[]{
            'G', 'I', 'F', '8', '9', 'a', 1, 0, 1, 0, 0x80, 0, 0, 255, 0, 0, 0, 0, 0,
            0x2C, 0, 0, 0, 0, 1, 0, 1, 0, 0, 2, 2, 0x44, 1, 0, 0x3B,
        };
        std::ofstream file(scratch.icon, std::ios::binary);
        file.write(reinterpret_cast<char const*>(bytes), sizeof(bytes));
        file.close();
        Check(file.good(), "Write the restored test icon");
    };

    mica::HomeImageFrames frames(scratch.root);
    auto const start = std::chrono::steady_clock::time_point{};
    Check(!frames.Update(style, start, false) && frames.Pixels().empty(), "A missing icon has no fallback pixels");
    std::ofstream(scratch.icon, std::ios::binary) << "GIF89a";
    Check(!frames.Update(style, start + 5s, false) && frames.Pixels().empty(), "A partial icon remains unavailable");
    writeIcon();
    Check(!frames.Update(style, start + 6s, false), "A failed icon decode must not retry on every paint");
    constexpr auto center = (mica::HomeImageSide + 1) * (mica::HomeImageSide / 2);
    Check(frames.Update(style, start + 10s, false) && !frames.Animated() &&
          frames.Pixels().size() == mica::HomeImageSide * mica::HomeImageSide &&
          frames.Pixels()[center] == 0xFFFF0000, "The same icon recovers without changing the theme or enabling animation");
    std::filesystem::remove(scratch.icon);
    Check(!frames.Update(style, start + 1h, true) && !frames.Pixels().empty() && frames.Pixels()[center] == 0xFFFF0000,
          "A decoded static icon stays available after an idle period without rereading the file");
    auto missing = style;
    missing.asset.fill(L'b');
    Check(frames.Update(missing, start + 2h, false) && frames.Pixels().empty(),
          "Switching to a missing asset must immediately discard the previous icon");
    writeIcon();
    Check(frames.Update(style, start + 2h + 50ms, false) && !frames.Pixels().empty(),
          "A different asset must not inherit the previous retry delay");
}

}
