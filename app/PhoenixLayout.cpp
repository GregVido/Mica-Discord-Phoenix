#include "PhoenixLayout.h"

#include <windows.h>

#include <algorithm>
#include <charconv>
#include <cstring>
#include <functional>
#include <memory>
#include <system_error>
#include <vector>

namespace mica {
namespace {

// Match the native GPUI rendering instructions. Relative branches and image references can move.
constexpr auto WindowPattern =
    "E8 ?? ?? ?? ?? 48 83 BD 10 03 00 00 FF 0F 84 ?? ?? ?? ?? "
    "0F 10 85 60 03 00 00 0F 29 85 E0 00 00 00 0F 10 85 50 03 00 00 0F 29 85 D0 00 00 00";
constexpr auto DrawPattern =
    "55 41 57 41 56 41 55 41 54 56 57 53 48 81 EC 68 04 00 00 48 8D AC 24 80 00 00 00 "
    "66 0F 7F BD D0 03 00 00 66 0F 7F B5 C0 03 00 00 48 C7 85 B8 03 00 00 FE FF FF FF "
    "48 83 B9 48 15 00 00 00 0F 84 ?? ?? ?? ?? 44 89 C3 48 89 D7 48 89 CE";
constexpr auto PreparePattern =
    "55 41 57 41 56 41 55 41 54 56 57 53 48 81 EC 78 03 00 00 48 8D AC 24 80 00 00 00 "
    "48 C7 85 F0 02 00 00 FE FF FF FF 49 89 D7 48 89 CE C6 82 F0 0A 00 00 00 "
    "4C 8B A2 E8 11 00 00 80 BA BA 15 00 00 00";
constexpr auto RestorePattern =
    "90 80 7D D8 01 75 ?? 48 8B 45 E0 48 89 45 E8 48 8D 45 E8 48 89 45 C8 "
    "48 8D 05 ?? ?? ?? ?? 48 89 45 D0 48 8D 0D ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? "
    "4C 8D 45 C8 41 B9 01 00 00 00 E8 ?? ?? ?? ?? 90 48 8D 4D E8 E8 ?? ?? ?? ?? 90 48 8B 7D F0";
constexpr uint8_t SkipPrefix[]{0x44, 0x8B, 0x8D, 0x30, 0x04, 0x00, 0x00, 0x44, 0x88, 0x7C, 0x24, 0x28,
                               0x48, 0x89, 0x7C, 0x24, 0x20, 0x48, 0x8D, 0x8D, 0xC0, 0x01, 0x00, 0x00,
                               0x48, 0x89, 0xDA, 0x45, 0x89, 0xF0, 0xE8};

template <typename T>
bool Read(std::span<const uint8_t> bytes, size_t position, T& result)
{
    if (position > bytes.size() || sizeof(result) > bytes.size() - position) return false;
    std::memcpy(&result, bytes.data() + position, sizeof(result));
    return true;
}

bool SameFunction(std::span<const uint8_t> bytes, IMAGE_SECTION_HEADER const& section,
                  IMAGE_DATA_DIRECTORY const& directory, uint32_t first, uint32_t second)
{
    if (directory.VirtualAddress < section.VirtualAddress) return false;
    auto const offset = directory.VirtualAddress - section.VirtualAddress;
    if (offset > section.SizeOfRawData || directory.Size > section.SizeOfRawData - offset) return false;
    auto const base = static_cast<size_t>(section.PointerToRawData) + offset;
    size_t low = 0;
    size_t high = directory.Size / sizeof(RUNTIME_FUNCTION);
    while (low < high) {
        auto const mid = low + (high - low) / 2;
        RUNTIME_FUNCTION entry{};
        if (!Read(bytes, base + mid * sizeof(entry), entry)) return false;
        if (first < entry.BeginAddress) high = mid;
        else if (first >= entry.EndAddress) low = mid + 1;
        else return second >= entry.BeginAddress && second < entry.EndAddress;
    }
    return false;
}

}

size_t FindUniquePattern(std::span<const uint8_t> bytes, std::string_view pattern)
{
    std::vector<uint8_t> values;
    std::vector<bool> significant;
    size_t anchorOffset = 0, anchorLength = 0, run = 0;
    while (!pattern.empty()) {
        if (pattern.front() == ' ') { pattern.remove_prefix(1); continue; }
        if (pattern.size() < 2) return std::string_view::npos;
        bool const wildcard = pattern.substr(0, 2) == "??";
        uint8_t value{};
        if (!wildcard) {
            auto const parsed = std::from_chars(pattern.data(), pattern.data() + 2, value, 16);
            if (parsed.ec != std::errc{} || parsed.ptr != pattern.data() + 2) return std::string_view::npos;
        }
        values.push_back(value);
        significant.push_back(!wildcard);
        run = wildcard ? 0 : run + 1;
        if (run > anchorLength) {
            anchorLength = run;
            anchorOffset = values.size() - run;
        }
        pattern.remove_prefix(2);
    }
    if (!anchorLength || values.size() > bytes.size()) return std::string_view::npos;
    auto const anchor = std::boyer_moore_horspool_searcher(values.data() + anchorOffset,
                                                           values.data() + anchorOffset + anchorLength);
    size_t result = std::string_view::npos;
    auto next = bytes.data() + anchorOffset;
    auto const end = bytes.data() + bytes.size();
    while (next < end) {
        auto const hit = std::search(next, end, anchor);
        if (hit == end) break;
        auto const start = static_cast<size_t>(hit - bytes.data()) - anchorOffset;
        if (values.size() > bytes.size() - start) break;
        bool match = true;
        for (size_t i = 0; i < values.size(); ++i) {
            if (significant[i] && values[i] != bytes[start + i]) { match = false; break; }
        }
        if (match) {
            if (result != std::string_view::npos) return std::string_view::npos;
            result = start;
        }
        next = hit + 1;
    }
    return result;
}

PhoenixLayout FindPhoenixLayout(std::filesystem::path const& path)
{
    auto const raw = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (raw == INVALID_HANDLE_VALUE) throw std::system_error(GetLastError(), std::system_category(), "Open Phoenix executable");
    std::unique_ptr<void, decltype(&CloseHandle)> file(raw, CloseHandle);
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.get(), &size)) throw std::system_error(GetLastError(), std::system_category(), "Read Phoenix file size");
    if (size.QuadPart <= 0 || size.QuadPart > 1024ll * 1024 * 1024) return {};
    std::unique_ptr<void, decltype(&CloseHandle)> map(CreateFileMappingW(file.get(), nullptr, PAGE_READONLY, 0, 0, nullptr), CloseHandle);
    if (!map) throw std::system_error(GetLastError(), std::system_category(), "Map Phoenix executable");
    auto const view = MapViewOfFile(map.get(), FILE_MAP_READ, 0, 0, 0);
    if (!view) throw std::system_error(GetLastError(), std::system_category(), "Read Phoenix image");
    std::unique_ptr<void, decltype(&UnmapViewOfFile)> mapped(view, UnmapViewOfFile);
    std::span bytes(static_cast<const uint8_t*>(view), static_cast<size_t>(size.QuadPart));

    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if (!Read(bytes, 0, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 ||
        !Read(bytes, static_cast<size_t>(dos.e_lfanew), nt) || nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt.FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER64)) return {};

    IMAGE_SECTION_HEADER textSection{}, unwindSection{};
    auto offset = static_cast<size_t>(dos.e_lfanew) + offsetof(IMAGE_NT_HEADERS64, OptionalHeader)
                + nt.FileHeader.SizeOfOptionalHeader;
    auto const unwind = nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    for (unsigned index = 0; index < nt.FileHeader.NumberOfSections; ++index, offset += sizeof(IMAGE_SECTION_HEADER)) {
        IMAGE_SECTION_HEADER section{};
        if (!Read(bytes, offset, section)) return {};
        if (std::memcmp(section.Name, ".text\0\0", sizeof(section.Name)) == 0 &&
            (section.Characteristics & IMAGE_SCN_MEM_EXECUTE)) textSection = section;
        if (unwind.VirtualAddress >= section.VirtualAddress &&
            unwind.VirtualAddress - section.VirtualAddress < section.SizeOfRawData) unwindSection = section;
    }
    if (!textSection.SizeOfRawData || textSection.PointerToRawData > bytes.size() ||
        textSection.SizeOfRawData > bytes.size() - textSection.PointerToRawData ||
        textSection.VirtualAddress > nt.OptionalHeader.SizeOfImage ||
        textSection.SizeOfRawData > nt.OptionalHeader.SizeOfImage - textSection.VirtualAddress) return {};
    auto const code = bytes.subspan(textSection.PointerToRawData, textSection.SizeOfRawData);
    auto const rva = [&](std::string_view pattern) -> uint32_t {
        auto const found = FindUniquePattern(code, pattern);
        return found == std::string_view::npos ? 0 : textSection.VirtualAddress + static_cast<uint32_t>(found);
    };

    PhoenixLayout layout{nt.FileHeader.TimeDateStamp, nt.OptionalHeader.SizeOfImage};
    layout.draw = rva(DrawPattern);
    layout.prepare = rva(PreparePattern);
    layout.restore = rva(RestorePattern);
    if (auto const window = rva(WindowPattern)) {
        int32_t displacement{};
        Read(code, window - textSection.VirtualAddress + 15, displacement);
        auto const destination = static_cast<int64_t>(window) + 19 + displacement;
        auto const inText = destination - textSection.VirtualAddress;
        if (inText >= 0 && static_cast<size_t>(inText) <= code.size() - sizeof(SkipPrefix) &&
            std::memcmp(code.data() + inText, SkipPrefix, sizeof(SkipPrefix)) == 0 &&
            unwindSection.SizeOfRawData && SameFunction(bytes, unwindSection, unwind, window, static_cast<uint32_t>(destination))) {
            layout.windowEntry = window;
            layout.withoutFrameHost = static_cast<uint32_t>(destination);
        }
    }
    return layout;
}

}
