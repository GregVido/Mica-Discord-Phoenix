#include "Launcher.h"
#include "Updates.h"
#include "Version.h"

#include <windows.h>
#include <shellapi.h>
#include <microsoft.ui.xaml.window.h>
#undef GetCurrentTime
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Composition.h>
#include <winrt/Microsoft.UI.Windowing.h>
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Markup.h>
#include <winrt/Microsoft.UI.Xaml.Hosting.h>
#include <winrt/Microsoft.UI.Xaml.Media.Animation.h>
#include <winrt/Microsoft.UI.Xaml.Media.Imaging.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.XamlTypeInfo.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.ViewManagement.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <fstream>
#include <string_view>

namespace {

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Windows::Data::Json;
using namespace std::chrono_literals;

constexpr auto Title = L"Mica Discord Phoenix";
constexpr std::array Materials{ L"acrylic", L"mica", L"mica-alt", L"solid" };
constexpr std::array MaterialLabels{ L"Acrylic", L"Mica", L"Mica Alt", L"Solid" };
constexpr std::array HdrOptions{ L"auto", L"solid", L"experimental" };

struct SurfaceStyle {
    wchar_t const* color;
    int opacity;
};

struct SurfaceDefinition {
    wchar_t const* key;
    wchar_t const* label;
    SurfaceStyle style;
};

constexpr SurfaceDefinition Surfaces[]{
    {L"Window", L"Window base", {L"#17131B", 28}},
    {L"Title", L"Title bar and header", {L"#211923", 48}},
    {L"Servers", L"Server rail", {L"#1D1620", 46}},
    {L"Channels", L"Channels and DMs", {L"#211923", 48}},
    {L"Chat", L"Main content", {L"#241B26", 52}},
    {L"Members", L"Members and profile", {L"#211923", 60}},
    {L"Composer", L"Message composer", {L"#302435", 80}},
    {L"Account", L"Account and voice controls", {L"#2C2231", 76}},
    {L"Controls", L"Cards and controls", {L"#382A3B", 88}},
};

struct Preset {
    wchar_t const* name;
    SurfaceStyle styles[std::size(Surfaces)];
};

constexpr Preset Presets[]{
    {L"Graphite", {{L"#14171D",32},{L"#1C2028",55},{L"#171B22",52},{L"#20242B",56},{L"#22262F",58},
                   {L"#20252F",64},{L"#2B313D",82},{L"#29313A",76},{L"#343B48",88}}},
    {L"Ember", {{L"#1B1319",34},{L"#3B2326",61},{L"#352026",57},{L"#302024",59},{L"#321D24",58},
                {L"#35232A",64},{L"#4A2B31",85},{L"#43262D",79},{L"#513338",88}}},
    {L"Glacier", {{L"#111C2A",28},{L"#20364C",55},{L"#162B40",50},{L"#1B3046",54},{L"#162941",50},
                  {L"#223A52",61},{L"#233B56",80},{L"#22354D",75},{L"#2C4664",85}}},
    {L"High contrast", {{L"#101117",60},{L"#161921",79},{L"#13161E",79},{L"#171922",83},{L"#181A22",86},
                        {L"#181B25",88},{L"#222631",94},{L"#212530",93},{L"#272D3A",96}}},
};

TextBlock Text(hstring const& value, double size = 14)
{
    TextBlock text;
    text.Text(value);
    text.FontSize(size);
    text.TextWrapping(TextWrapping::Wrap);
    return text;
}

StackPanel Horizontal(double gap)
{
    StackPanel row;
    row.Orientation(Orientation::Horizontal);
    row.Spacing(gap);
    return row;
}

template <typename Handler>
Button Action(hstring const& label, Handler handler)
{
    Button button;
    button.Content(box_value(label));
    button.Click([handler](auto const&, auto const&) { handler(); });
    return button;
}

Windows::UI::Color Color(std::wstring_view hex)
{
    if (hex.size() != 7 || hex[0] != L'#' ||
        hex.find_first_not_of(L"0123456789ABCDEFabcdef", 1) != std::wstring_view::npos) {
        throw hresult_error(E_INVALIDARG, L"Invalid RGB color.");
    }
    auto const rgb = std::stoul(std::wstring(hex.substr(1)), nullptr, 16);
    return {255, static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb)};
}

std::wstring Hex(Windows::UI::Color c)
{
    wchar_t result[8]{};
    swprintf_s(result, L"#%02X%02X%02X", unsigned(c.R), unsigned(c.G), unsigned(c.B));
    return result;
}

Media::SolidColorBrush Brush(std::wstring_view color) { return Media::SolidColorBrush(Color(color)); }

Border Card(UIElement const& child)
{
    Border border;
    border.CornerRadius({14, 14, 14, 14});
    border.BorderThickness({1, 1, 1, 1});
    border.BorderBrush(Brush(L"#463541"));
    border.Background(Brush(L"#252029"));
    border.Padding({18, 15, 18, 15});
    border.Child(child);
    return border;
}

void Reveal(UIElement const& element, bool enabled, std::chrono::milliseconds delay = 0ms)
{
    if (!enabled) return;
    auto visual = Hosting::ElementCompositionPreview::GetElementVisual(element);
    auto compositor = visual.Compositor();
    auto easing = compositor.CreateCubicBezierEasingFunction({0.18f, 0.8f}, {0.25f, 1.0f});
    auto fade = compositor.CreateScalarKeyFrameAnimation();
    fade.InsertKeyFrame(0.0f, 0.0f);
    fade.InsertKeyFrame(1.0f, 1.0f, easing);
    fade.Duration(300ms);
    fade.DelayTime(delay);
    auto slide = compositor.CreateVector3KeyFrameAnimation();
    slide.InsertKeyFrame(0.0f, {0, 10, 0});
    slide.InsertKeyFrame(1.0f, {0, 0, 0}, easing);
    slide.Duration(360ms);
    slide.DelayTime(delay);
    Hosting::ElementCompositionPreview::SetIsTranslationEnabled(element, true);
    visual.StartAnimation(L"Opacity", fade);
    visual.Properties().StartAnimation(L"Translation", slide);
}

ScrollViewer Scroll(UIElement const& child)
{
    ScrollViewer scroll;
    scroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
    scroll.Content(child);
    return scroll;
}

struct SettingsWindow : std::enable_shared_from_this<SettingsWindow> {
    Window window;
    RadioButtons materials;
    ComboBox hdr;
    ComboBox preset;
    InfoBar status;
    TextBlock sessionText;
    TextBlock updateText;
    Button checkButton;
    Button installButton;
    ProgressRing updateProgress;
    ToggleSwitch startup;
    ToggleSwitch redirect;
    Microsoft::UI::Dispatching::DispatcherQueueTimer sessionTimer{nullptr};
    std::optional<mica::Update> update;
    bool animate = Windows::UI::ViewManagement::UISettings().AnimationsEnabled();
    bool closed{};
    bool updatingShortcuts{};

    struct SurfaceRow {
        ColorPicker picker;
        Button swatch;
        Slider opacity;
        TextBlock percentage;
    };
    std::array<SurfaceRow, std::size(Surfaces)> rows;

    SettingsWindow()
    {
        window.Title(Title);
        auto hwnd = WindowHandle();
        auto titleBar = window.AppWindow().TitleBar();
        titleBar.BackgroundColor(Color(L"#18151C"));
        titleBar.ForegroundColor(Color(L"#F6EAF0"));
        titleBar.InactiveBackgroundColor(Color(L"#18151C"));
        titleBar.InactiveForegroundColor(Color(L"#BBA9B5"));
        titleBar.ButtonBackgroundColor(Color(L"#18151C"));
        titleBar.ButtonForegroundColor(Color(L"#F6EAF0"));
        titleBar.ButtonInactiveBackgroundColor(Color(L"#18151C"));
        titleBar.ButtonInactiveForegroundColor(Color(L"#BBA9B5"));
        titleBar.ButtonHoverBackgroundColor(Color(L"#48323E"));
        titleBar.ButtonHoverForegroundColor(Color(L"#FFF0E1"));
        auto icon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101));
        SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(icon));
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(icon));
        auto const dpi = GetDpiForWindow(hwnd);
        SetWindowPos(hwnd, nullptr, 0, 0, MulDiv(820, dpi, 96), MulDiv(900, dpi, 96),
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);

        Grid root;
        root.RequestedTheme(ElementTheme::Dark);
        root.Background(Brush(L"#18151C"));
        RowDefinition heroRow;
        heroRow.Height({1, GridUnitType::Auto});
        root.RowDefinitions().Append(heroRow);
        RowDefinition contentRow;
        contentRow.Height({1, GridUnitType::Star});
        root.RowDefinitions().Append(contentRow);
        RowDefinition actionsRow;
        actionsRow.Height({1, GridUnitType::Auto});
        root.RowDefinitions().Append(actionsRow);

        auto heading = Horizontal(17);
        Image logo;
        logo.Width(72);
        logo.Height(72);
        logo.VerticalAlignment(VerticalAlignment::Center);
        auto logoPath = mica::Executable().parent_path() / (animate ? L"logo-animated.gif" : L"logo.png");
        if (std::filesystem::is_regular_file(logoPath)) {
            auto uri = std::wstring(L"file:///") + logoPath.generic_wstring();
            Media::Imaging::BitmapImage bitmap;
            bitmap.AutoPlay(animate);
            bitmap.UriSource(Windows::Foundation::Uri(uri));
            logo.Source(bitmap);
            heading.Children().Append(logo);
        }
        StackPanel title;
        title.Spacing(3);
        auto name = Text(Title, 32);
        name.Foreground(Brush(L"#FFD0A8"));
        name.FontWeight({650});
        title.Children().Append(name);
        auto version = Text(hstring(std::wstring(L"Windows 11 x64  ·  v") + mica::Version), 13);
        version.Foreground(Brush(L"#F6B584"));
        title.Children().Append(version);
        sessionText = Text(L"Loading profile…", 13);
        sessionText.Foreground(Brush(L"#F1E3EC"));
        sessionText.MaxWidth(540);
        title.Children().Append(sessionText);
        heading.Children().Append(title);
        auto hero = Card(heading);
        hero.Margin({22, 18, 22, 6});
        Media::LinearGradientBrush glow;
        glow.StartPoint({0, 0});
        glow.EndPoint({1, 1});
        Media::GradientStop warm;
        warm.Color(Color(L"#532D2A"));
        Media::GradientStop cool;
        cool.Color(Color(L"#292233"));
        cool.Offset(1);
        glow.GradientStops().Append(warm);
        glow.GradientStops().Append(cool);
        hero.Background(glow);
        root.Children().Append(hero);

        Pivot tabs;
        tabs.Margin({22, 0, 22, 0});
        Grid::SetRow(tabs, 1);
        root.Children().Append(tabs);
        StackPanel appearancePage;
        appearancePage.Spacing(12);
        appearancePage.Padding({0, 4, 10, 10});
        auto appearance = Horizontal(25);
        materials.Header(box_value(L"Backdrop"));
        materials.MaxColumns(2);
        for (auto label : MaterialLabels) materials.Items().Append(box_value(label));
        appearance.Children().Append(materials);
        StackPanel options;
        options.Spacing(8);
        hdr.Header(box_value(L"HDR text protection"));
        hdr.Items().Append(box_value(L"Automatic · Solid on HDR"));
        hdr.Items().Append(box_value(L"Always use solid rendering"));
        hdr.Items().Append(box_value(L"Allow translucency on HDR (experimental)"));
        options.Children().Append(hdr);
        preset.Header(box_value(L"Palette preset"));
        preset.Items().Append(box_value(L"Custom"));
        for (auto const& item : Presets) preset.Items().Append(box_value(item.name));
        preset.SelectedIndex(0);
        options.Children().Append(preset);
        appearance.Children().Append(options);
        auto appearanceCard = Card(appearance);
        appearancePage.Children().Append(appearanceCard);

        StackPanel palette;
        palette.Spacing(4);
        auto paletteTitle = Text(L"Surface colors and opacity", 18);
        paletteTitle.FontWeight({600});
        palette.Children().Append(paletteTitle);
        for (size_t i = 0; i < rows.size(); ++i) palette.Children().Append(BuildRow(i));
        auto paletteCard = Card(palette);
        appearancePage.Children().Append(paletteCard);
        PivotItem appearanceTab;
        appearanceTab.Header(box_value(L"Appearance"));
        appearanceTab.Content(Scroll(appearancePage));
        tabs.Items().Append(appearanceTab);

        StackPanel footer;
        footer.Spacing(9);
        footer.Padding({22, 10, 22, 16});
        footer.Background(Brush(L"#211A23"));
        auto buttons = Horizontal(8);
        auto launch = Action(L"Save and open Discord", [this] {
            Run([this] { Save(); mica::Launch(); }, L"Profile saved. Opening Discord Phoenix…");
        });
        launch.Background(Brush(L"#FFAE72"));
        launch.Foreground(Brush(L"#21140C"));
        buttons.Children().Append(launch);
        buttons.Children().Append(Action(L"Save profile", [this] {
            Run([this] { Save(); }, L"Profile saved.");
        }));
        buttons.Children().Append(Action(L"Reset palette", [this, paletteCard] {
            LoadDefaultPalette();
            Reveal(paletteCard, animate);
        }));
        status.IsClosable(true);
        footer.Children().Append(status);
        footer.Children().Append(buttons);
        Grid::SetRow(footer, 2);
        root.Children().Append(footer);

        StackPanel managePage;
        managePage.Spacing(12);
        managePage.Padding({0, 4, 10, 12});
        StackPanel shortcuts;
        shortcuts.Spacing(8);
        shortcuts.Children().Append(Text(L"Automatic launch", 19));
        shortcuts.Children().Append(Action(L"Create desktop and Start menu shortcuts", [this] {
            Run([] { mica::CreateShortcuts(); }, L"Mica shortcuts created. They load your profile each time.");
        }));
        startup.Header(box_value(L"Open themed Discord when I sign in to Windows"));
        redirect.Header(box_value(L"Use the Discord shortcut in my Start menu"));
        startup.IsOn(mica::StartAtSignIn());
        redirect.IsOn(mica::UsesDiscordShortcut());
        startup.Toggled([this](auto const&, auto const&) {
            Toggle(startup, mica::SetStartAtSignIn, L"Windows sign-in setting updated.");
        });
        redirect.Toggled([this](auto const&, auto const&) {
            Toggle(redirect, mica::RedirectDiscordShortcut, L"Discord Start menu shortcut updated.");
        });
        shortcuts.Children().Append(startup);
        shortcuts.Children().Append(redirect);
        shortcuts.Children().Append(Text(L"Quit Discord from the notification area on first use, then use a Mica shortcut. Restart Discord after changing Solid or HDR settings.", 13));
        auto launchCard = Card(shortcuts);
        managePage.Children().Append(launchCard);

        StackPanel updates;
        updates.Spacing(8);
        updates.Children().Append(Text(L"App updates", 19));
        updateText = Text(L"Checking for updates…", 14);
        updates.Children().Append(updateText);
        auto updateActions = Horizontal(10);
        checkButton = Action(L"Check for updates", [this] { CheckUpdates(true); });
        installButton = Action(L"Download and install", [this] { InstallUpdate(); });
        installButton.Visibility(Visibility::Collapsed);
        updateProgress.Width(20);
        updateProgress.Height(20);
        updateProgress.Visibility(Visibility::Collapsed);
        updateActions.Children().Append(checkButton);
        updateActions.Children().Append(installButton);
        updateActions.Children().Append(updateProgress);
        updates.Children().Append(updateActions);
        auto updateCard = Card(updates);
        managePage.Children().Append(updateCard);

        StackPanel diagnostics;
        diagnostics.Spacing(8);
        diagnostics.Children().Append(Text(L"Diagnostics", 19));
        diagnostics.Children().Append(Action(L"Open profile and launch log folder", [this] {
            Run(mica::OpenDataFolder);
        }));
        managePage.Children().Append(Card(diagnostics));
        PivotItem manageTab;
        manageTab.Header(box_value(L"Launch & updates"));
        manageTab.Content(Scroll(managePage));
        tabs.Items().Append(manageTab);
        tabs.SelectionChanged([this, appearanceCard, paletteCard, launchCard, updateCard](auto const& sender, auto const&) {
            if (sender.template as<Pivot>().SelectedIndex() == 0) {
                Reveal(appearanceCard, animate);
                Reveal(paletteCard, animate, 45ms);
            } else {
                Reveal(launchCard, animate);
                Reveal(updateCard, animate, 45ms);
            }
        });
        hero.Loaded([this, appearanceCard, paletteCard](auto const& sender, auto const&) {
            Reveal(sender.template as<UIElement>(), animate);
            Reveal(appearanceCard, animate, 45ms);
            Reveal(paletteCard, animate, 80ms);
        });
        window.Content(root);
        LoadDefaults();
        Run([this] { Load(); });
        preset.SelectionChanged([this, paletteCard](auto const&, auto const&) {
            auto const selected = preset.SelectedIndex();
            if (selected < 1) return;
            for (size_t i = 0; i < rows.size(); ++i) {
                auto const style = Presets[selected - 1].styles[i];
                SetStyle(i, style.color, style.opacity);
            }
            Reveal(paletteCard, animate);
            SetStatus(L"Palette loaded. Save it to use it on the next launch.", InfoBarSeverity::Informational);
        });
        sessionTimer = window.DispatcherQueue().CreateTimer();
        sessionTimer.Interval(900ms);
        sessionTimer.Tick([this](auto const&, auto const&) { RefreshSession(); });
        sessionTimer.Start();
        RefreshSession();
        window.Closed([this](auto const&, auto const&) {
            closed = true;
            sessionTimer.Stop();
        });
    }

    HWND WindowHandle()
    {
        HWND hwnd{};
        check_hresult(window.as<IWindowNative>()->get_WindowHandle(&hwnd));
        return hwnd;
    }

    StackPanel BuildRow(size_t i)
    {
        auto row = Horizontal(12);
        auto label = Text(Surfaces[i].label);
        label.Width(184);
        label.VerticalAlignment(VerticalAlignment::Center);
        auto& controls = rows[i];
        controls.swatch.Width(90);
        controls.picker.IsAlphaEnabled(false);
        controls.picker.IsHexInputVisible(true);
        Flyout palette;
        palette.Content(controls.picker);
        controls.swatch.Flyout(palette);
        Automation::AutomationProperties::SetName(controls.swatch, std::wstring(Surfaces[i].label) + L" color");
        controls.opacity.Minimum(0);
        controls.opacity.Maximum(100);
        controls.opacity.StepFrequency(1);
        controls.opacity.Width(230);
        Automation::AutomationProperties::SetName(controls.opacity, std::wstring(Surfaces[i].label) + L" opacity");
        controls.percentage.Width(44);
        controls.percentage.VerticalAlignment(VerticalAlignment::Center);
        controls.picker.ColorChanged([this, i](auto const&, auto const& args) {
            SetSwatch(i, args.NewColor());
        });
        controls.opacity.ValueChanged([this, i](auto const&, auto const& args) {
            SetPercentage(i, args.NewValue());
        });
        row.Children().Append(label);
        row.Children().Append(controls.swatch);
        row.Children().Append(controls.opacity);
        row.Children().Append(controls.percentage);
        return row;
    }

    void SetSwatch(size_t i, Windows::UI::Color color)
    {
        auto& swatch = rows[i].swatch;
        swatch.Content(box_value(Hex(color)));
        swatch.Background(Media::SolidColorBrush(color));
        auto const luma = color.R * .2126 + color.G * .7152 + color.B * .0722;
        swatch.Foreground(Media::SolidColorBrush(Color(luma > 145 ? L"#18151A" : L"#FFFFFF")));
    }

    void SetPercentage(size_t i, double value)
    {
        rows[i].percentage.Text(std::to_wstring(std::lround(value)) + L"%");
    }

    void SetStyle(size_t i, std::wstring_view hex, double opacity)
    {
        auto const color = Color(hex);
        rows[i].picker.Color(color);
        rows[i].opacity.Value(opacity);
        SetSwatch(i, color);
        SetPercentage(i, opacity);
    }

    void LoadDefaults()
    {
        materials.SelectedIndex(0);
        hdr.SelectedIndex(0);
        LoadDefaultPalette();
    }

    void LoadDefaultPalette()
    {
        preset.SelectedIndex(0);
        for (size_t i = 0; i < rows.size(); ++i) {
            auto const style = Surfaces[i].style;
            SetStyle(i, style.color, style.opacity);
        }
    }

    void Load()
    {
        auto const path = mica::AppData() / L"profile.json";
        if (!std::filesystem::exists(path)) return;
        std::ifstream input(path, std::ios::binary);
        if (!input) throw hresult_error(E_FAIL, L"The saved profile could not be opened.");
        std::string bytes((std::istreambuf_iterator<char>(input)), {});
        if (bytes.starts_with("\xef\xbb\xbf")) bytes.erase(0, 3);
        auto const profile = JsonObject::Parse(to_hstring(bytes));
        auto backdrop = profile.GetNamedString(L"backdrop", L"acrylic");
        auto hdrMode = profile.GetNamedString(L"hdr", L"auto");
        for (size_t i = 0; i < Materials.size(); ++i) {
            if (backdrop == Materials[i]) materials.SelectedIndex(static_cast<int>(i));
        }
        for (size_t i = 0; i < HdrOptions.size(); ++i) {
            if (hdrMode == HdrOptions[i]) hdr.SelectedIndex(static_cast<int>(i));
        }
        auto const surfaces = profile.GetNamedObject(L"areas", JsonObject());
        for (size_t i = 0; i < rows.size(); ++i) {
            auto const surface = surfaces.GetNamedObject(Surfaces[i].key, JsonObject());
            auto const color = surface.GetNamedString(L"color", Surfaces[i].style.color);
            auto const opacity = surface.GetNamedNumber(L"opacity", Surfaces[i].style.opacity);
            SetStyle(i, color, std::clamp(opacity, 0.0, 100.0));
        }
    }

    void Save()
    {
        JsonObject profile;
        profile.SetNamedValue(L"backdrop", JsonValue::CreateStringValue(Materials.at(materials.SelectedIndex())));
        profile.SetNamedValue(L"hdr", JsonValue::CreateStringValue(HdrOptions.at(hdr.SelectedIndex())));
        JsonObject surfaces;
        for (size_t i = 0; i < rows.size(); ++i) {
            JsonObject surface;
            surface.SetNamedValue(L"color", JsonValue::CreateStringValue(Hex(rows[i].picker.Color())));
            surface.SetNamedValue(L"opacity", JsonValue::CreateNumberValue(std::lround(rows[i].opacity.Value())));
            surfaces.SetNamedValue(Surfaces[i].key, surface);
        }
        profile.SetNamedValue(L"areas", surfaces);
        auto const directory = mica::AppData();
        std::filesystem::create_directories(directory);
        auto const file = directory / L"profile.json";
        auto const pending = directory / (L"profile-" + std::to_wstring(GetCurrentProcessId()) + L".tmp");
        std::ofstream output(pending, std::ios::binary | std::ios::trunc);
        output << to_string(profile.Stringify()) << '\n';
        output.close();
        if (!output || !MoveFileExW(pending.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            std::error_code ignored;
            std::filesystem::remove(pending, ignored);
            throw hresult_error(E_FAIL, L"The profile could not be saved.");
        }
    }

    void SetStatus(hstring const& message, InfoBarSeverity severity)
    {
        status.Message(message);
        status.Severity(severity);
        status.IsOpen(true);
    }

    void RefreshSession()
    {
        try { sessionText.Text(mica::SessionStatus()); }
        catch (hresult_error const&) { sessionText.Text(L"Open Diagnostics to review the last launch."); }
        catch (std::exception const&) { sessionText.Text(L"Open Diagnostics to review the last launch."); }
    }

    void SetUpdateBusy(bool busy)
    {
        checkButton.IsEnabled(!busy);
        installButton.IsEnabled(!busy);
        updateProgress.IsActive(busy);
        updateProgress.Visibility(busy ? Visibility::Visible : Visibility::Collapsed);
    }

    fire_and_forget CheckUpdates(bool interactive)
    {
        auto lifetime = shared_from_this();
        apartment_context ui;
        SetUpdateBusy(true);
        updateText.Text(L"Checking GitHub Releases…");
        std::optional<mica::Update> result;
        hstring failure;
        co_await resume_background();
        try { result = mica::CheckForUpdate(); }
        catch (hresult_error const& error) { failure = error.message(); }
        catch (std::exception const& error) { failure = to_hstring(error.what()); }
        co_await ui;
        if (closed) co_return;
        SetUpdateBusy(false);
        update = std::move(result);
        installButton.Visibility(update ? Visibility::Visible : Visibility::Collapsed);
        if (update) {
            updateText.Text(L"Version " + update->tag + L" is available.");
            if (!interactive) SetStatus(L"An update is available under Launch & updates.", InfoBarSeverity::Informational);
        } else if (!failure.empty()) {
            updateText.Text(L"Update check failed. " + std::wstring(failure));
        } else {
            updateText.Text(L"You’re up to date.");
        }
    }

    fire_and_forget InstallUpdate()
    {
        auto lifetime = shared_from_this();
        if (!update) co_return;
        if (mica::SessionActive()) {
            updateText.Text(L"Quit the Mica-managed Discord session before installing an update.");
            co_return;
        }
        apartment_context ui;
        auto const release = *update;
        SetUpdateBusy(true);
        updateText.Text(L"Downloading and verifying the installer…");
        std::filesystem::path installer;
        hstring failure;
        co_await resume_background();
        try { installer = mica::DownloadUpdate(release); }
        catch (hresult_error const& error) { failure = error.message(); }
        catch (std::exception const& error) { failure = to_hstring(error.what()); }
        co_await ui;
        if (closed) co_return;
        SetUpdateBusy(false);
        if (!failure.empty()) {
            updateText.Text(failure);
            co_return;
        }
        if (mica::SessionActive()) {
            updateText.Text(L"Quit Discord before running the verified installer.");
            co_return;
        }
        if (Run([&] { mica::OpenFile(installer); })) window.Close();
    }

    bool Run(auto&& action, hstring const& message = {})
    {
        try {
            action();
            if (!message.empty()) SetStatus(message, InfoBarSeverity::Success);
            return true;
        } catch (hresult_error const& error) {
            SetStatus(error.message(), InfoBarSeverity::Error);
        } catch (std::exception const& error) {
            SetStatus(to_hstring(error.what()), InfoBarSeverity::Error);
        }
        return false;
    }

    void Toggle(ToggleSwitch const& control, void (*change)(bool), hstring const& message)
    {
        if (updatingShortcuts) return;
        auto const enabled = control.IsOn();
        if (!Run([=] { change(enabled); }, message)) {
            updatingShortcuts = true;
            control.IsOn(!enabled);
            updatingShortcuts = false;
        }
    }
};

struct App : ApplicationT<App, Markup::IXamlMetadataProvider> {
    std::shared_ptr<SettingsWindow> settings;
    XamlTypeInfo::XamlControlsXamlMetaDataProvider metadata;

    Markup::IXamlType GetXamlType(Windows::UI::Xaml::Interop::TypeName const& type)
    {
        return metadata.GetXamlType(type);
    }

    Markup::IXamlType GetXamlType(hstring const& name) { return metadata.GetXamlType(name); }
    com_array<Markup::XmlnsDefinition> GetXmlnsDefinitions() { return metadata.GetXmlnsDefinitions(); }

    void OnLaunched(LaunchActivatedEventArgs const&)
    {
        try {
            Resources().MergedDictionaries().Append(XamlControlsResources());
            settings = std::make_shared<SettingsWindow>();
            settings->window.Activate();
            settings->CheckUpdates(false);
        } catch (hresult_error const& error) {
            MessageBoxW(nullptr, error.message().c_str(), Title, MB_OK | MB_ICONERROR);
            Exit();
        } catch (std::exception const& error) {
            MessageBoxW(nullptr, to_hstring(error.what()).c_str(), Title, MB_OK | MB_ICONERROR);
            Exit();
        }
    }
};

}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR command, int)
{
    try {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        if (std::wstring_view(command) == L"--discord") return mica::RunDiscord();
        if (std::wstring_view(command) == L"--refresh-shortcuts") { mica::RefreshShortcuts(); return 0; }
        if (std::wstring_view(command) == L"--remove-shortcuts") { mica::RemoveShortcuts(); return 0; }
        Application::Start([](auto&&) { winrt::make<App>(); });
        return 0;
    } catch (winrt::hresult_error const& error) {
        MessageBoxW(nullptr, error.message().c_str(), Title, MB_OK | MB_ICONERROR);
    } catch (std::exception const& error) {
        MessageBoxW(nullptr, winrt::to_hstring(error.what()).c_str(), Title, MB_OK | MB_ICONERROR);
    }
    return 1;
}
