#pragma once

#include "../app/BuildCache.h"

namespace {

void Check(bool result, char const* message);

void TestBuildCache()
{
    using mica::BuildUse;
    mica::BuildCache cache;
    mica::BuildStamp stamp{1, 2, 300, 400};
    std::filesystem::path const newest = L"phoenix-2.0.10/Discord.exe";
    std::filesystem::path const running = L"phoenix-2.0.9/Discord.exe";
    auto const inspect = [&](auto const&) { return std::optional{stamp}; };
    bool complete{};
    unsigned reads{};
    auto const read = [&](auto const& image) {
        ++reads;
        mica::PhoenixLayout layout{};
        layout.timestamp = image == newest ? 10 : 9;
        if (complete) layout.draw = layout.prepare = layout.restore =
            layout.rendererWindowOffset = layout.sceneQuadsOffset = 1;
        return layout;
    };
    auto const get = [&](auto const& image, BuildUse use) { return cache.Get(image, use, inspect, read); };
    Check(!get(newest, BuildUse::Installed).HasPalette() && !get(newest, BuildUse::Installed).HasPalette() && reads == 1,
          "An idle unsupported build should not be read on every poll");
    complete = true;
    Check(get(newest, BuildUse::Running).HasPalette() && get(newest, BuildUse::Running).HasPalette() && reads == 2,
          "Launch must recheck a negative result and reuse a confirmed match");
    ++stamp.size;
    Check(get(newest, BuildUse::Running).HasPalette() && reads == 3, "Changed file size must invalidate the cache");
    ++stamp.fileId;
    Check(get(newest, BuildUse::Running).HasPalette() && reads == 4, "A replacement can retain size and timestamp");
    ++stamp.modified;
    Check(get(newest, BuildUse::Running).HasPalette() && reads == 5, "In-place updates must invalidate the cache");
    Check(get(running, BuildUse::Running).timestamp == 9 && reads == 6, "Use the running build even during a staged update");

    auto const changing = [&](auto const& image) {
        ++stamp.fileId;
        return read(image);
    };
    Check(!cache.Get(newest, BuildUse::Running, inspect, changing).HasPalette() && reads == 8,
          "A changing file must never yield a layout, even after the bounded retry");
    Check(get(newest, BuildUse::Running).HasPalette() && reads == 9, "Discard unstable results");
    auto const missing = [](auto const&) { return std::optional<mica::BuildStamp>{}; };
    Check(!cache.Get(newest, BuildUse::Running, missing, read).HasPalette() && reads == 9,
          "An unavailable file must not reuse a previous result");
}

}
