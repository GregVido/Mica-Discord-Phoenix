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
    "55 41 57 41 56 41 55 41 54 56 57 53 48 81 EC ?? ?? 00 00 48 8D AC 24 80 00 00 00 "
    "66 0F 7F BD ?? ?? 00 00 66 0F 7F B5 ?? ?? 00 00 48 C7 85 ?? ?? 00 00 FE FF FF FF "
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

// Stable 2.0.101652 wraps frame preparation like Development, but retains
// the Stable window, scene and renderer layouts. Match the pair together.
constexpr auto StableWrappedDrawPattern =
    "55 41 57 41 56 41 55 41 54 56 57 53 48 81 EC ?? ?? 00 00 48 8D AC 24 80 00 00 00 "
    "66 0F 7F BD ?? ?? 00 00 66 0F 7F B5 ?? ?? 00 00 48 C7 85 ?? ?? 00 00 FE FF FF FF "
    "48 83 B9 48 15 00 00 00 0F 84 ?? ?? ?? ?? 45 89 C5 48 89 CE 48 89 95 ?? ?? 00 00 "
    "48 8B 91 68 04 00 00 48 8B 81 70 04 00 00";
constexpr auto StableWrappedPreparePattern =
    "55 56 57 53 48 83 EC 68 48 8D 6C 24 60 48 C7 45 00 FE FF FF FF "
    "48 89 D7 48 89 CE C6 82 F0 0A 00 00 00 48 8B 9A E8 11 00 00 "
    "48 89 D1 4C 89 C2 45 89 C8 E8 ?? ?? ?? ?? 48 3B 9F E8 11 00 00 0F 95 C1 0A 8F F0 0A 00 00";

// The newer gpui_renderer_d3d11 build wraps frame preparation in a separate function.
// Its renderer and scene moved their fields, but the quad format is unchanged.
constexpr auto D3D11DrawPattern =
    "55 41 57 41 56 41 55 41 54 56 57 53 48 81 EC ?? ?? 00 00 48 8D AC 24 80 00 00 00 "
    "66 0F 7F BD ?? ?? 00 00 66 0F 7F B5 ?? ?? 00 00 48 C7 85 ?? ?? 00 00 FE FF FF FF "
    "48 83 B9 50 15 00 00 00 0F 84 ?? ?? ?? ?? 44 89 C3 48 89 D7 48 89 CE "
    "48 8B 91 30 04 00 00 48 8B 81 38 04 00 00";
constexpr auto D3D11PreparePattern =
    "55 56 57 53 48 83 EC 68 48 8D 6C 24 60 48 C7 45 00 FE FF FF FF "
    "48 89 D7 48 89 CE C6 82 B8 0A 00 00 00 48 8B 9A B0 11 00 00 "
    "48 89 D1 4C 89 C2 45 89 C8 E8 ?? ?? ?? ?? 48 3B 9F B0 11 00 00 0F 95 C1 0A 8F B8 0A 00 00";
constexpr auto D3D11RestorePattern =
    "90 80 7D E0 01 75 ?? 48 8B 45 E8 48 89 45 F0 48 8D 45 F0 48 89 45 D0 "
    "48 8D 05 ?? ?? ?? ?? 48 89 45 D8 48 8D 0D ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? "
    "4C 8D 45 D0 41 B9 01 00 00 00 E8 ?? ?? ?? ?? 90 48 8D 4D F0 E8 ?? ?? ?? ?? 90 48 8B 7D F8";
constexpr auto D3D11WindowPattern =
    "E8 ?? ?? ?? ?? 48 83 BD 30 03 00 00 FF 0F 84 ?? ?? ?? ?? "
    "0F 10 85 80 03 00 00 0F 29 85 60 01 00 00 0F 10 85 70 03 00 00 0F 29 85 50 01 00 00";
constexpr uint8_t D3D11SkipPrefix[]{
    0x44, 0x8B, 0xBD, 0x50, 0x04, 0x00, 0x00, 0x44, 0x88, 0x64, 0x24, 0x28, 0x48, 0x89, 0x7C, 0x24,
    0x20, 0x48, 0x8D, 0x4D, 0xB0, 0x48, 0x89, 0xDA, 0x45, 0x89, 0xF0, 0x45, 0x89, 0xF9, 0xE8,
};

template <typename T>
bool Read(std::span<const uint8_t> bytes, size_t position, T& result)
{
    if (position > bytes.size() || sizeof(result) > bytes.size() - position) return false;
    std::memcpy(&result, bytes.data() + position, sizeof(result));
    return true;
}

// Local variables can grow between builds. The saved registers and exception
// slot still have fixed distances from the incoming stack pointer. Check all
// the variable operands together, including the wrapped renderer's scene slot.
bool DrawFrame(std::span<const uint8_t> code, bool wrapped)
{
    uint32_t frame{}, saved7{}, saved6{}, exception{}, scene{};
    return Read(code, 15, frame) && frame >= 0x300 && frame <= 0x700 && frame % 16 == 8 &&
           Read(code, 31, saved7) && saved7 == frame - 0x98 &&
           Read(code, 39, saved6) && saved6 == frame - 0xA8 &&
           Read(code, 46, exception) && exception == frame - 0xB0 &&
           (!wrapped || (Read(code, 77, scene) && scene == frame - 0xB8));
}

// Inspect only the validated draw function's own layer iteration. The two
// operands must refer to consecutive vector fields and the expected GPUI
// layout. Unknown formats still get the normal palette, without layer edits.
void InspectLayers(PhoenixLayout& layout, std::span<const uint8_t> draw)
{
    auto const pos = FindUniquePattern(draw, "4C 8B 87 ?? ?? 00 00 4C 69 8F ?? ?? 00 00 ?? ?? 00 00");
    uint32_t address{}, length{}, stride{};
    if (pos == std::string_view::npos || !Read(draw, pos + 3, address) || !Read(draw, pos + 10, length) ||
        !Read(draw, pos + 14, stride) || length != address + sizeof(uintptr_t)) return;
    if ((layout.sceneQuadsOffset == 0x6C8 && address == 0x8A0 && stride == 0x9C8) ||
        (layout.sceneQuadsOffset == 0x6B0 && address == 0x8B8 && stride == 0xA10)) {
        layout.layerOffset = address;
        layout.layerStride = stride;
    }
}

RUNTIME_FUNCTION FunctionAt(std::span<const uint8_t> bytes, IMAGE_SECTION_HEADER const& section,
                            IMAGE_DATA_DIRECTORY const& directory, uint32_t address)
{
    if (directory.VirtualAddress < section.VirtualAddress) return {};
    auto const offset = directory.VirtualAddress - section.VirtualAddress;
    if (offset > section.SizeOfRawData || directory.Size > section.SizeOfRawData - offset) return {};
    auto const base = static_cast<size_t>(section.PointerToRawData) + offset;
    size_t low = 0;
    size_t high = directory.Size / sizeof(RUNTIME_FUNCTION);
    while (low < high) {
        auto const mid = low + (high - low) / 2;
        RUNTIME_FUNCTION entry{};
        if (!Read(bytes, base + mid * sizeof(entry), entry)) return {};
        if (address < entry.BeginAddress) high = mid;
        else if (address >= entry.EndAddress) low = mid + 1;
        else return entry;
    }
    return {};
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
    return InspectPhoenixLayout({static_cast<const uint8_t*>(view), static_cast<size_t>(size.QuadPart)});
}

PhoenixLayout InspectPhoenixLayout(std::span<const uint8_t> bytes)
{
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

    auto const relativeTarget = [&](uint32_t operand) -> uint32_t {
        int32_t displacement{};
        if (operand < textSection.VirtualAddress || !Read(code, operand - textSection.VirtualAddress, displacement)) return 0;
        auto const target = static_cast<int64_t>(operand) + 4 + displacement;
        if (target < textSection.VirtualAddress || static_cast<size_t>(target - textSection.VirtualAddress) >= code.size()) return 0;
        return static_cast<uint32_t>(target);
    };
    auto const match = [&](std::string_view draw, std::string_view prepare, std::string_view restore,
                           std::string_view windowPattern, std::span<uint8_t const> skip,
                           uint32_t hwndOffset, uint32_t sceneOffset, uint32_t frameHostOffset) {
        PhoenixLayout layout{nt.FileHeader.TimeDateStamp, nt.OptionalHeader.SizeOfImage};
        layout.draw = rva(draw);
        if (!layout.draw) return PhoenixLayout{};
        auto const body = code.subspan(layout.draw - textSection.VirtualAddress);
        if (!DrawFrame(body, draw == StableWrappedDrawPattern)) return PhoenixLayout{};
        layout.prepare = rva(prepare);
        layout.restore = rva(restore);
        if (!layout.prepare || layout.restore < textSection.VirtualAddress + 5 ||
            code[layout.restore - textSection.VirtualAddress - 5] != 0xE8 ||
            relativeTarget(layout.restore - 4) != layout.prepare) return PhoenixLayout{};
        layout.rendererWindowOffset = hwndOffset;
        layout.sceneQuadsOffset = sceneOffset;
        auto const function = FunctionAt(bytes, unwindSection, unwind, layout.draw);
        if (function.BeginAddress == layout.draw && function.EndAddress - layout.draw <= body.size())
            InspectLayers(layout, body.first(function.EndAddress - layout.draw));
        auto const window = rva(windowPattern);
        auto const destination = window ? relativeTarget(window + 15) : 0;
        auto const caller = FunctionAt(bytes, unwindSection, unwind, window);
        if (destination && skip.size() <= code.size() - (destination - textSection.VirtualAddress) &&
            std::memcmp(code.data() + destination - textSection.VirtualAddress, skip.data(), skip.size()) == 0 &&
            destination >= caller.BeginAddress && destination < caller.EndAddress) {
            layout.windowEntry = window;
            layout.withoutFrameHost = destination;
            layout.frameHostOffset = frameHostOffset;
        }
        return layout;
    };
    if (auto layout = match(StableWrappedDrawPattern, StableWrappedPreparePattern, RestorePattern, WindowPattern,
                            SkipPrefix, 0x1540, 0x6C8, 0x310); layout.HasPalette()) return layout;
    if (auto layout = match(DrawPattern, PreparePattern, RestorePattern, WindowPattern,
                            SkipPrefix, 0x1540, 0x6C8, 0x310); layout.HasPalette()) return layout;
    return match(D3D11DrawPattern, D3D11PreparePattern, D3D11RestorePattern, D3D11WindowPattern,
                 D3D11SkipPrefix, 0x1548, 0x6B0, 0x330);
}

}
