#pragma once

#include "PhoenixLayout.h"

#include <optional>

namespace mica {

struct BuildStamp {
    uint32_t volume;
    uint64_t fileId, size, modified;
    bool operator==(BuildStamp const&) const = default;
};

enum class BuildUse { Installed, Running };

// One entry per monitored channel. The updater can replace an executable
// without changing its path or its last-write time.
class BuildCache {
    struct Entry {
        std::filesystem::path image;
        BuildStamp stamp;
        PhoenixLayout layout;
    };
    std::optional<Entry> entry;

public:
    template<typename Inspect, typename Load>
    PhoenixLayout Get(std::filesystem::path const& image, BuildUse use, Inspect inspect, Load load)
    {
        bool const running = use == BuildUse::Running;
        for (int attempt = 0; attempt < (running ? 2 : 1); ++attempt) {
            auto const before = inspect(image);
            // A negative result avoids rescanning an idle client every second,
            // but might have come from an incomplete download. Recheck on launch.
            if (before && entry && entry->image == image && entry->stamp == *before &&
                (!running || entry->layout.HasPalette())) return entry->layout;
            entry.reset();
            if (!before) continue;
            auto const layout = load(image);
            if (before != inspect(image)) continue;
            entry = Entry{image, *before, layout};
            return layout;
        }
        return {};
    }
};

}
