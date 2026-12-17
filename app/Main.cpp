#include "BackgroundAsset.h"
#include "Launcher.h"
#include "Localization.h"

#include "Motion.h"
#include "Profile.h"
#include "Updates.h"
#include "Version.h"

#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <microsoft.ui.xaml.window.h>
#undef GetCurrentTime
#include "HomeIcon.h"
#include "GradientBrush.h"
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
#include <winrt/Microsoft.UI.Xaml.Shapes.h>
#include <winrt/Microsoft.UI.Xaml.XamlTypeInfo.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.UI.ViewManagement.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <functional>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

namespace {


using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace std::chrono_literals;
using mica::locale::Format;
using mica::locale::Tr;
using mica::locale::Preference;

constexpr auto Title = L"Mica Discord Phoenix";
constexpr std::array Materials{ mica::Material::Acrylic, mica::Material::Mica, mica::Material::MicaAlt, mica::Material::Solid };
constexpr std::array MaterialLabels{ L"Acrylic", L"Mica", L"Mica Alt", L"Solid" };
constexpr std::array HdrOptions{ mica::HdrPolicy::Automatic, mica::HdrPolicy::Solid, mica::HdrPolicy::Experimental };

constexpr std::array SurfaceLabels{
    L"Window base", L"Title bar and header", L"Server rail", L"Channels and DMs", L"Main content",
    L"Members list", L"Message composer", L"Account and voice controls", L"Cards and controls", L"Profile card background",
    L"Discord accent", L"Shadows",
};
static_assert(SurfaceLabels.size() == mica::AreaCount);

hstring LocalizedMessage(hstring const& message)
{
    return hstring(mica::locale::Message(message));
}

TextBlock Text(std::wstring_view value, double size = 14)
{
    TextBlock text;
    text.Text(hstring(value));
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
    button.Content(Text(label));
    Automation::AutomationProperties::SetName(button, label);
    button.Click([handler](auto const&, auto const&) { handler(); });
    return button;
}

FontIcon Icon(wchar_t const* glyph)
{
    FontIcon icon;
    icon.Glyph(glyph);
    icon.FontSize(16);
    return icon;
}

template <typename Handler>
Button IconAction(wchar_t const* glyph, wchar_t const* label, Handler handler, bool showLabel = false)
{
    auto button = Action(label, handler);
    auto icon = Icon(glyph);
    if (showLabel) {
        auto content = Horizontal(8);
        content.Children().Append(icon);
        content.Children().Append(Text(label));
        button.Content(content);
    } else {
        button.Content(icon);
        button.Width(38);
        button.Padding({0, 0, 0, 0});
    }
    button.MinHeight(38);
    Automation::AutomationProperties::SetName(button, label);
    ToolTipService::SetToolTip(button, box_value(hstring(label)));
    return button;
}

Grid ResponsiveColumns(FrameworkElement const& left, FrameworkElement const& right, double stackBelow,
                       double leftWeight = 1)
{
    Grid columns;
    columns.ColumnSpacing(16);
    columns.RowSpacing(10);
    ColumnDefinition leftColumn;
    leftColumn.Width({leftWeight, GridUnitType::Star});
    columns.ColumnDefinitions().Append(leftColumn);
    columns.ColumnDefinitions().Append(ColumnDefinition());
    for (int i = 0; i < 2; ++i) {
        RowDefinition row;
        row.Height({1, GridUnitType::Auto});
        columns.RowDefinitions().Append(row);
    }
    Grid::SetColumn(right, 1);
    columns.Children().Append(left);
    columns.Children().Append(right);
    columns.SizeChanged([left, right, stackBelow](auto const&, SizeChangedEventArgs const& args) {
        bool const stack = args.NewSize().Width < stackBelow;
        Grid::SetColumnSpan(left, stack ? 2 : 1);
        Grid::SetColumnSpan(right, stack ? 2 : 1);
        Grid::SetColumn(right, stack ? 0 : 1);
        Grid::SetRow(right, stack ? 1 : 0);
    });
    return columns;
}

Windows::UI::Color Color(std::wstring_view hex)
{
    auto const rgb = mica::ParseRgb(hex);
    return {255, static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb)};
}

uint32_t Rgb(Windows::UI::Color color)
{
    return (static_cast<uint32_t>(color.R) << 16) | (static_cast<uint32_t>(color.G) << 8) | color.B;
}

std::wstring Hex(Windows::UI::Color c)
{
    wchar_t result[8]{};
    swprintf_s(result, L"#%02X%02X%02X", unsigned(c.R), unsigned(c.G), unsigned(c.B));
    return result;
}

Media::SolidColorBrush Brush(std::wstring_view color, uint8_t alpha = 255)
{
    auto value = Color(color);
    value.A = alpha;
    return Media::SolidColorBrush(value);
}

void PaintSwatch(Button const& swatch, Windows::UI::Color color)
{
    swatch.Content(box_value(Hex(color)));
    swatch.Background(Media::SolidColorBrush(color));
    auto const luma = color.R * .2126 + color.G * .7152 + color.B * .0722;
    swatch.Foreground(Brush(luma > 145 ? L"#18151A" : L"#FFFFFF"));
}

TextBlock SectionTitle(std::wstring_view label)
{
    auto title = Text(label, 21);
    title.FontWeight({650});
    return title;
}

Border Card(UIElement const& child)
{
    Border border;
    border.CornerRadius({16, 16, 16, 16});
    border.BorderThickness({1, 1, 1, 1});
    border.BorderBrush(Brush(L"#443546", 214));
    border.Background(Brush(L"#24202B", 220));
    border.Padding({20, 17, 20, 17});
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

Image Flame(double size, bool animate)
{
    Image logo;
    logo.Width(size);
    logo.Height(size);
    auto const path = mica::Executable().parent_path() / (animate ? L"logo-animated.gif" : L"logo-flame.png");
    if (std::filesystem::is_regular_file(path)) {
        Media::Imaging::BitmapImage bitmap;
        bitmap.AutoPlay(animate);
        bitmap.UriSource(Windows::Foundation::Uri(std::wstring(L"file:///") + path.generic_wstring()));
        logo.Source(bitmap);
    }
    return logo;
}

void Accent(Button const& button)
{
    button.Background(Brush(L"#FF985A"));
    button.Foreground(Brush(L"#26150F"));
    button.FontWeight({650});
}

StackPanel PageHeading(hstring const& title, hstring const& subtitle)
{
    StackPanel content;
    content.Spacing(5);
    auto heading = Text(title, 35);
    heading.FontWeight({650});
    heading.Foreground(Brush(L"#FFF0E8"));
    content.Children().Append(heading);
    auto note = Text(subtitle, 14);
    note.Foreground(Brush(L"#C4B6C7"));
    content.Children().Append(note);
    return content;
}

enum class FileKind { Theme, HomeIcon, Background };

std::optional<std::filesystem::path> SelectFile(HWND owner, bool save, std::wstring name = {}, FileKind kind = FileKind::Theme)
{
    auto dialog = winrt::create_instance<IFileDialog>(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog);
    FILEOPENDIALOGOPTIONS options{};
    check_hresult(dialog->GetOptions(&options));
    check_hresult(dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | (save ? FOS_OVERWRITEPROMPT : FOS_FILEMUSTEXIST)));
    COMDLG_FILTERSPEC type{Tr(L"Mica theme (*.json)"), L"*.json"};
    if (kind == FileKind::Background) {
        type = {Tr(L"Background images (*.jpg, *.png, *.gif, *.bmp)"), L"*.jpg;*.jpeg;*.png;*.gif;*.bmp"};
        check_hresult(dialog->SetTitle(Tr(L"Choose a Discord background")));
    } else if (kind == FileKind::HomeIcon) {
        type = {L"Images (*.png, *.jpg, *.gif, *.bmp)", L"*.png;*.jpg;*.jpeg;*.gif;*.bmp"};
        check_hresult(dialog->SetTitle(Tr(L"Choose a Discord Home icon")));
    }
    check_hresult(dialog->SetFileTypes(1, &type));
    if (kind == FileKind::Theme) check_hresult(dialog->SetDefaultExtension(L"json"));
    if (save) {
        for (auto& ch : name) if (std::wstring_view(L"\\/:*?\"<>|").find(ch) != std::wstring_view::npos) ch = L'_';
        check_hresult(dialog->SetFileName((name + L".json").c_str()));
    }
    auto const shown = dialog->Show(owner);
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) return std::nullopt;
    check_hresult(shown);
    winrt::com_ptr<IShellItem> item;
    check_hresult(dialog->GetResult(item.put()));
    PWSTR path{};
    check_hresult(item->GetDisplayName(SIGDN_FILESYSPATH, &path));
    std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> owned(path, CoTaskMemFree);
    return std::filesystem::path(owned.get());
}

struct EditorState {
    mica::Profile profile;
    std::vector<mica::Theme> themes;
    int themeSelection;
};

struct SettingsWindow : std::enable_shared_from_this<SettingsWindow> {
    Preference preference;
    std::function<void(Preference)> changeLanguage;
    Window window;
    ComboBox language;
    RadioButtons materials;
    ComboBox hdr;
    ComboBox preset;
    InfoBar status;
    TextBlock updateText;
    Button checkButton;
    Button installButton;
    ProgressRing updateProgress;
    ToggleSwitch startup;
    ToggleSwitch redirect;
    ToggleSwitch keepBackdrop;
    ToggleSwitch protectChatText;
    ToggleSwitch profileCapture;
    TextBlock profileCaptureHint;
    Grid root;
    Grid pages;
    std::array<UIElement, 3> pageViews{nullptr, nullptr, nullptr};
    std::array<Button, 3> navigation{nullptr, nullptr, nullptr};
    StackPanel clientRows;
    TextBlock clientCount;
    TextBlock clientHint;
    Border completion;
    Grid completionStage;
    Image completionFlame;
    TextBlock completionTitle;
    TextBlock completionDetail;
    ProgressRing setupProgress;
    ComboBox themePicker;
    TextBlock themeHint;
    StackPanel themeActions;
    ComboBox borderMode;
    ComboBox cornerMode;
    ColorPicker borderPicker;
    Button borderSwatch;
    Border framePreview;
    ComboBox homeIconMode;
    TextBlock homeIconHint;
    mica::HomeIconStyle homeIcon;
    using WallpaperField = uint32_t mica::BackgroundStyle::*;
    mica::BackgroundStyle wallpaper;
    std::vector<std::pair<Slider, WallpaperField>> wallpaperSliders;
    Canvas wallpaperViewport;
    Image wallpaperPreview;
    TextBlock wallpaperPlaceholder;
    TextBlock wallpaperHint;
    uint64_t wallpaperRevision{};
    Button chooseWallpaper{nullptr};
    Button resetWallpaper{nullptr};
    Button removeWallpaper{nullptr};
    std::vector<mica::DiscordClient> clients;
    std::vector<mica::Theme> themes;
    int themeSelection{-1};
    Microsoft::UI::Dispatching::DispatcherQueueTimer sessionTimer{nullptr};
    Microsoft::UI::Dispatching::DispatcherQueueTimer liveTimer{nullptr};
    std::optional<mica::Update> update;
    bool animate = Windows::UI::ViewManagement::UISettings().AnimationsEnabled();
    bool closed{};
    bool updatingShortcuts{};
    bool refreshingThemes{};
    bool configuring{};
    bool installingUpdate{};

    std::array<FrameworkElement, 3> themeSections{nullptr, nullptr, nullptr};
    std::array<Button, 3> themeTabs;
    std::array<mica::PaletteEntry, mica::AreaCount> editorPalette = mica::Ember.palette;
    std::array<uint32_t, mica::AreaCount> surfaceBlur{};
    mica::Area selectedArea{mica::Chat};
    bool loadingSurface{};
    ComboBox surfacePicker;
    std::array<Button, mica::AreaCount> surfaceButtons;
    std::array<Border, mica::AreaCount> surfaceChips;
    TextBlock surfaceTitle, surfaceNote;
    Border fillPreview, opacityPreview, capturePanel;
    Grid modeRow, angleRow, blurRow, colorRow;
    std::array<Button, 3> fillButtons;
    std::array<Button, 2> colorButtons;
    std::array<ColorPicker, 2> colorPickers;
    Button swapColors{nullptr};
    Slider opacitySlider, angleSlider, blurSlider;
    TextBlock opacityValue, blurValue;
    NumberBox angleValue;

    SettingsWindow(Preference initialLanguage, std::function<void(Preference)> onLanguageChanged,
                   std::optional<EditorState> editor = {})
        : preference(initialLanguage), changeLanguage(std::move(onLanguageChanged))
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
        SetWindowPos(hwnd, nullptr, 0, 0, MulDiv(1120, dpi, 96), MulDiv(840, dpi, 96),
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);

        Grid frame;
        frame.RequestedTheme(ElementTheme::Dark);
        Media::LinearGradientBrush background;
        background.StartPoint({0, 0});
        background.EndPoint({1, 1});
        Media::GradientStop warm;
        warm.Color(Color(L"#211924"));
        Media::GradientStop deep;
        deep.Color(Color(L"#100F18"));
        deep.Offset(1);
        background.GradientStops().Append(warm);
        background.GradientStops().Append(deep);
        frame.Background(background);
        frame.Language(mica::locale::French() ? L"fr-FR" : L"en-US");
        Grid particles;
        particles.IsHitTestVisible(false);
        frame.Children().Append(particles);

        ColumnDefinition railColumn;
        railColumn.Width({207, GridUnitType::Pixel});
        frame.ColumnDefinitions().Append(railColumn);
        frame.ColumnDefinitions().Append(ColumnDefinition());
        auto rail = BuildRail();
        Grid::SetColumnSpan(particles, 2);
        frame.Children().Append(rail);

        RowDefinition main;
        main.Height({1, GridUnitType::Star});
        RowDefinition feedback;
        feedback.Height({1, GridUnitType::Auto});
        root.RowDefinitions().Append(main);
        root.RowDefinitions().Append(feedback);
        Grid::SetColumn(root, 1);
        frame.Children().Append(root);
        root.Children().Append(pages);
        status.IsClosable(true);
        status.Margin({26, 0, 26, 14});
        Grid::SetRow(status, 1);
        root.Children().Append(status);

        pageViews = {BuildDashboard(), BuildThemes(), BuildSettings()};
        for (auto const& toggle : {startup, redirect, keepBackdrop, protectChatText, profileCapture}) {
            toggle.OnContent(box_value(Tr(L"On")));
            toggle.OffContent(box_value(Tr(L"Off")));
        }
        for (auto const& page : pageViews) pages.Children().Append(page);
        window.Content(frame);
        mica::motion::Embers(particles, animate);
        if (editor) {
            SetEditor(editor->profile);
            themes = std::move(editor->themes);
            themeSelection = editor->themeSelection;
        } else {
            Run(mica::EnsureDiscordMonitor);
            SetEditor({});
            Run([this] {
                auto const startup = mica::LoadStartupProfile(ProfilePath());
                SetEditor(startup.profile);
                themes = mica::LoadThemes(ThemesPath());
                themeSelection = startup.SelectedIndex(themes);
            });
        }
        RefreshThemePicker();
        RefreshPalette();
        liveTimer = window.DispatcherQueue().CreateTimer();
        liveTimer.Interval(40ms);
        liveTimer.IsRepeating(false);
        liveTimer.Tick([this](auto const&, auto const&) {
            SendPreview(CurrentProfile());
            RefreshPalette();
        });
        materials.SelectionChanged([this](auto const&, auto const&) { RefreshWallpaperHint(); QueueLive(); });
        hdr.SelectionChanged([this](auto const&, auto const&) { RefreshWallpaperHint(); QueueLive(); });
        keepBackdrop.Toggled([this](auto const&, auto const&) { QueueLive(); });
        protectChatText.Toggled([this](auto const&, auto const&) { QueueLive(); });
        profileCapture.Toggled([this](auto const&, auto const&) {
            RefreshProfileCapture();
            if (profileCapture.IsOn()) SendPreview(CurrentProfile());
            else mica::StopProfileCapture();
        });
        preset.SelectionChanged([this](auto const&, auto const&) {
            auto const selected = preset.SelectedIndex();
            if (selected < 1) return;
            auto const& item = mica::Presets.at(selected - 1);
            if (!CurrentProfile().MatchesPreset(item)) ApplyPreset(item);
        });
        sessionTimer = window.DispatcherQueue().CreateTimer();
        sessionTimer.Interval(1050ms);
        sessionTimer.Tick([this](auto const&, auto const&) { RefreshClients(); });
        sessionTimer.Start();
        RefreshClients(true);
        ShowPage(editor ? 2 : 0);
        window.Closed([this](auto const&, auto const&) {
            closed = true;
            sessionTimer.Stop();
            liveTimer.Stop();
            if (profileCapture.IsOn()) mica::StopProfileCapture();
        });
    }

    Border BuildRail()
    {
        Grid layout;
        RowDefinition body;
        body.Height({1, GridUnitType::Star});
        RowDefinition footer;
        footer.Height({1, GridUnitType::Auto});
        layout.RowDefinitions().Append(body);
        layout.RowDefinitions().Append(footer);
        StackPanel links;
        links.Spacing(8);
        auto brand = Horizontal(8);
        brand.Margin({1, 4, 0, 19});
        brand.Children().Append(Flame(43, animate));
        StackPanel wordmark;
        wordmark.VerticalAlignment(VerticalAlignment::Center);
        auto name = Text(L"Mica", 25);
        name.FontWeight({700});
        name.Foreground(Brush(L"#FFC49D"));
        wordmark.Children().Append(name);
        auto subtitle = Text(L"Discord Phoenix", 13);
        subtitle.Foreground(Brush(L"#D2B9C9"));
        wordmark.Children().Append(subtitle);
        brand.Children().Append(wordmark);
        links.Children().Append(brand);
        const std::array labels{L"Installations", Tr(L"Themes"), Tr(L"Settings")};
        constexpr std::array icons{L"\uE7F4", L"\uE790", L"\uE713"};
        for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
            auto row = Horizontal(11);
            FontIcon icon;
            icon.Glyph(icons.at(i));
            icon.FontSize(16);
            row.Children().Append(icon);
            auto label = Text(labels.at(i), 15);
            label.FontWeight({600});
            row.Children().Append(label);
            auto button = Action(labels.at(i), [this, i] { ShowPage(i); });
            button.Content(row);
            Automation::AutomationProperties::SetName(button, labels.at(i));
            button.Padding({12, 12, 12, 12});
            button.HorizontalAlignment(HorizontalAlignment::Stretch);
            button.HorizontalContentAlignment(HorizontalAlignment::Left);
            navigation.at(i) = button;
            links.Children().Append(button);
        }
        layout.Children().Append(links);
        auto version = Text(std::wstring(L"Version ") + mica::Version, 12);
        version.Foreground(Brush(L"#AE99AE"));
        version.Margin({10, 0, 0, 10});
        Grid::SetRow(version, 1);
        layout.Children().Append(version);
        Border panel;
        panel.BorderBrush(Brush(L"#3D303E"));
        panel.BorderThickness({0, 0, 1, 0});
        panel.Background(Brush(L"#1D1822", 232));
        panel.Padding({17, 18, 17, 14});
        panel.Child(layout);
        return panel;
    }

    void ShowPage(int selected)
    {
        for (int i = 0; i < static_cast<int>(pageViews.size()); ++i) {
            pageViews.at(i).Visibility(i == selected ? Visibility::Visible : Visibility::Collapsed);
            navigation.at(i).Background(Brush(i == selected ? L"#492D32" : L"#241C28", i == selected ? 255 : 0));
            navigation.at(i).Foreground(Brush(i == selected ? L"#FFD0AC" : L"#DCDFE7"));
        }
        Reveal(pageViews.at(selected), animate);
    }

    StackPanel Page(hstring const& title, hstring const& subtitle)
    {
        StackPanel page;
        page.Padding({27, 21, 28, 22});
        page.Spacing(16);
        page.Children().Append(PageHeading(title, subtitle));
        return page;
    }

    UIElement BuildDashboard()
    {
        auto page = Page(Tr(L"Discord installations"), Tr(L"Choose a detected client to install, restart or remove the effects."));
        Grid overview;
        overview.ColumnDefinitions().Append(ColumnDefinition());
        ColumnDefinition image;
        image.Width({115, GridUnitType::Pixel});
        overview.ColumnDefinitions().Append(image);
        StackPanel info;
        info.VerticalAlignment(VerticalAlignment::Center);
        info.Spacing(8);
        clientCount.FontSize(22);
        clientCount.FontWeight({650});
        clientCount.Foreground(Brush(L"#FFD2B4"));
        info.Children().Append(clientCount);
        clientHint.FontSize(14);
        clientHint.TextWrapping(TextWrapping::Wrap);
        clientHint.Foreground(Brush(L"#E0C8D2"));
        info.Children().Append(clientHint);
        auto setup = Horizontal(9);
        setupProgress.Width(20);
        setupProgress.Height(20);
        setupProgress.Visibility(Visibility::Collapsed);
        setup.Children().Append(setupProgress);
        setup.Children().Append(Action(Tr(L"Scan again"), [this] { RefreshClients(true); }));
        info.Children().Append(setup);
        overview.Children().Append(info);
        auto logo = Flame(91, animate);
        Grid::SetColumn(logo, 1);
        overview.Children().Append(logo);
        auto hero = Card(overview);
        Media::LinearGradientBrush glow;
        glow.StartPoint({0, 0});
        glow.EndPoint({1, .9f});
        Media::GradientStop amber;
        amber.Color(Color(L"#49292A"));
        Media::GradientStop violet;
        violet.Color(Color(L"#282039"));
        violet.Offset(1);
        glow.GradientStops().Append(amber);
        glow.GradientStops().Append(violet);
        hero.Background(glow);
        page.Children().Append(hero);

        StackPanel result;
        result.Spacing(4);
        completionStage.Height(104);
        completionFlame = Flame(76, false);
        completionStage.Children().Append(completionFlame);
        result.Children().Append(completionStage);
        completionTitle.FontSize(25);
        completionTitle.FontWeight({700});
        completionTitle.HorizontalAlignment(HorizontalAlignment::Center);
        completionTitle.Foreground(Brush(L"#FFC28B"));
        result.Children().Append(completionTitle);
        completionDetail.TextWrapping(TextWrapping::Wrap);
        completionDetail.TextAlignment(TextAlignment::Center);
        completionDetail.HorizontalAlignment(HorizontalAlignment::Center);
        result.Children().Append(completionDetail);
        auto dismiss = Action(Tr(L"Done"), [this] { completion.Visibility(Visibility::Collapsed); });
        dismiss.HorizontalAlignment(HorizontalAlignment::Center);
        dismiss.Margin({0, 7, 0, 0});
        result.Children().Append(dismiss);
        completion = Card(result);
        completion.Background(Brush(L"#3C252E", 242));
        completion.Visibility(Visibility::Collapsed);
        page.Children().Append(completion);

        clientRows.Spacing(11);
        page.Children().Append(clientRows);
        return Scroll(page);
    }

    static void Highlight(Button const& button, bool active)
    {
        button.Background(Brush(active ? L"#583335" : L"#251F2B", active ? 255 : 0));
        button.BorderBrush(Brush(L"#F69A66", active ? 100 : 0));
        button.Foreground(Brush(active ? L"#FFCCAA" : L"#D9CADA"));
        button.FontWeight({static_cast<uint16_t>(active ? 650 : 400)});
    }

    void ShowThemeSection(size_t index, bool transition)
    {
        for (size_t i = 0; i < themeSections.size(); ++i) {
            Highlight(themeTabs[i], i == index);
            themeSections[i].Visibility(i == index ? Visibility::Visible : Visibility::Collapsed);
        }
        Reveal(themeSections[index], transition && animate);
    }

    UIElement BuildThemes()
    {
        Grid page;
        page.Padding({26, 18, 26, 16});
        page.RowSpacing(12);
        RowDefinition head;
        head.Height({1, GridUnitType::Auto});
        page.RowDefinitions().Append(head);
        page.RowDefinitions().Append(RowDefinition());
        StackPanel header;
        header.Spacing(10);
        StackPanel heading;
        auto title = Text(Tr(L"Themes"), 32);
        title.FontWeight({650});
        title.Foreground(Brush(L"#FFF0E8"));
        heading.Children().Append(title);
        themeHint.FontSize(13);
        themeHint.TextWrapping(TextWrapping::Wrap);
        themeHint.Foreground(Brush(L"#C9B6C7"));
        heading.Children().Append(themeHint);
        auto apply = IconAction(L"\uE73E", Tr(L"Apply to Discord"), [this] {
            Run([this] { Save(); }, Tr(L"Theme applied to Discord."));
        }, true);
        Accent(apply);
        apply.HorizontalAlignment(HorizontalAlignment::Right);
        apply.VerticalAlignment(VerticalAlignment::Center);
        header.Children().Append(ResponsiveColumns(heading, apply, 450, 1.8));

        themePicker.HorizontalAlignment(HorizontalAlignment::Stretch);
        Automation::AutomationProperties::SetName(themePicker, Tr(L"Theme library"));
        themePicker.SelectionChanged([this](auto const&, auto const&) {
            if (!refreshingThemes) SelectTheme(themePicker.SelectedIndex() - 1);
        });
        auto toolbar = Horizontal(5);
        toolbar.HorizontalAlignment(HorizontalAlignment::Right);
        toolbar.Children().Append(IconAction(L"\uE710", Tr(L"New theme"), [this] { NameTheme(false); }));
        toolbar.Children().Append(IconAction(L"\uE8B5", Tr(L"Import theme"), [this] { Import(); }));
        themeActions = Horizontal(5);
        themeActions.Margin({6, 0, 0, 0});
        themeActions.Children().Append(IconAction(L"\uE74E", Tr(L"Save theme changes"), [this] { SaveTheme(); }));
        themeActions.Children().Append(IconAction(L"\uE70F", Tr(L"Rename theme"), [this] { NameTheme(true); }));
        themeActions.Children().Append(IconAction(L"\uE896", Tr(L"Export theme"), [this] { Export(); }));
        themeActions.Children().Append(IconAction(L"\uE74D", Tr(L"Delete theme"), [this] { DeleteTheme(); }));
        toolbar.Children().Append(themeActions);
        Grid libraryPicker;
        libraryPicker.ColumnSpacing(12);
        ColumnDefinition caption;
        caption.Width({1, GridUnitType::Auto});
        libraryPicker.ColumnDefinitions().Append(caption);
        libraryPicker.ColumnDefinitions().Append(ColumnDefinition());
        auto libraryLabel = Text(Tr(L"Theme library"), 13);
        libraryLabel.VerticalAlignment(VerticalAlignment::Center);
        libraryLabel.FontWeight({600});
        libraryLabel.Foreground(Brush(L"#F4C4AA"));
        libraryPicker.Children().Append(libraryLabel);
        themePicker.VerticalAlignment(VerticalAlignment::Center);
        Grid::SetColumn(themePicker, 1);
        libraryPicker.Children().Append(themePicker);
        auto library = Card(ResponsiveColumns(libraryPicker, toolbar, 620, 1.25));
        library.Padding({12, 8, 12, 8});
        header.Children().Append(library);

        Grid tabs;
        tabs.ColumnSpacing(4);
        constexpr std::array labels{L"Colors", L"Backdrop", L"Window & icon"};
        constexpr std::array glyphs{L"\uE790", L"\uE91B", L"\uE7F4"};
        for (size_t i = 0; i < labels.size(); ++i) {
            tabs.ColumnDefinitions().Append(ColumnDefinition());
            auto& tab = themeTabs[i];
            tab = IconAction(glyphs[i], Tr(labels[i]), [this, i] { ShowThemeSection(i, true); }, true);
            tab.HorizontalAlignment(HorizontalAlignment::Stretch);
            Grid::SetColumn(tab, static_cast<int>(i));
            tabs.Children().Append(tab);
        }
        header.Children().Append(tabs);
        page.Children().Append(header);
        StackPanel appearance;
        appearance.Spacing(12);
        appearance.Children().Append(BuildFrameCard());
        appearance.Children().Append(BuildHomeIconCard());
        themeSections = {BuildColors(), BuildBackdrop(), Scroll(appearance)};
        for (auto const& section : themeSections) {
            Grid::SetRow(section, 1);
            page.Children().Append(section);
        }
        ShowThemeSection(0, false);
        // Keep the header fixed at normal sizes. A small or highly scaled
        // window can scroll the entire page to reach the independent panels.
        auto viewport = Scroll(page);
        viewport.HorizontalScrollMode(ScrollMode::Enabled);
        viewport.HorizontalScrollBarVisibility(ScrollBarVisibility::Auto);
        viewport.SizeChanged([page](auto const&, SizeChangedEventArgs const& args) {
            auto const size = args.NewSize();
            page.Width(std::max(540.0f, size.Width));
            page.Height(std::max(590.0f, size.Height));
        });
        return viewport;
    }

    ScrollViewer BuildBackdrop()
    {
        StackPanel page;
        page.Spacing(12);
        materials.Header(box_value(Tr(L"Backdrop")));
        materials.MaxColumns(2);
        for (auto label : MaterialLabels) materials.Items().Append(box_value(Tr(label)));
        StackPanel options;
        options.Spacing(7);
        keepBackdrop.Header(box_value(Tr(L"Keep backdrop visible in the background")));
        hdr.Header(box_value(Tr(L"HDR text protection")));
        hdr.Items().Append(box_value(Tr(L"Automatic · Solid on HDR")));
        hdr.Items().Append(box_value(Tr(L"Always solid")));
        hdr.Items().Append(box_value(Tr(L"Allow transparency on HDR")));
        Automation::AutomationProperties::SetHelpText(hdr, Tr(L"Transparency on HDR is experimental."));
        options.Children().Append(hdr);
        options.Children().Append(keepBackdrop);
        page.Children().Append(Card(ResponsiveColumns(materials, options, 565)));
        page.Children().Append(BuildWallpaperCard());
        return Scroll(page);
    }

    Grid BuildColors()
    {
        Grid workspace;
        workspace.ColumnSpacing(12);
        ColumnDefinition rail;
        rail.Width({263, GridUnitType::Pixel});
        workspace.ColumnDefinitions().Append(rail);
        workspace.ColumnDefinitions().Append(ColumnDefinition());
        RowDefinition first;
        first.Height({1, GridUnitType::Auto});
        workspace.RowDefinitions().Append(first);
        workspace.RowDefinitions().Append(RowDefinition());

        StackPanel navigator;
        navigator.Spacing(8);
        auto presetLabel = Text(Tr(L"Palette preset"), 13);
        presetLabel.FontWeight({600});
        presetLabel.Foreground(Brush(L"#F4C4AA"));
        presetLabel.Margin({6, 2, 0, 0});
        navigator.Children().Append(presetLabel);
        preset.HorizontalAlignment(HorizontalAlignment::Stretch);
        Automation::AutomationProperties::SetName(preset, Tr(L"Palette preset"));
        preset.Items().Append(box_value(Tr(L"Custom")));
        for (auto const& item : mica::Presets) preset.Items().Append(box_value(item.name));
        preset.SelectedIndex(0);
        auto reset = IconAction(L"\uE72C", Tr(L"Reset palette"), [this] {
            protectChatText.IsOn(mica::Profile{}.protectChatText);
            surfaceBlur.fill(0);
            ApplyPreset(mica::Ember);
        });
        Grid presets;
        presets.ColumnSpacing(6);
        presets.ColumnDefinitions().Append(ColumnDefinition());
        ColumnDefinition end;
        end.Width({1, GridUnitType::Auto});
        presets.ColumnDefinitions().Append(end);
        Grid::SetColumn(reset, 1);
        presets.Children().Append(preset);
        presets.Children().Append(reset);
        navigator.Children().Append(presets);
        surfacePicker.HorizontalAlignment(HorizontalAlignment::Stretch);
        Automation::AutomationProperties::SetName(surfacePicker, Tr(L"Surface"));
        navigator.Children().Append(surfacePicker);
        StackPanel list;
        list.Spacing(2);
        for (size_t i = 0; i < SurfaceLabels.size(); ++i) {
            auto const label = Tr(SurfaceLabels[i]);
            surfacePicker.Items().Append(box_value(label));
            auto& button = surfaceButtons[i];
            button = Action(label, [this, i] { SelectSurface(static_cast<mica::Area>(i)); });
            auto& chip = surfaceChips[i];
            chip.Width(22);
            chip.Height(22);
            chip.CornerRadius({6, 6, 6, 6});
            chip.BorderThickness({1, 1, 1, 1});
            chip.BorderBrush(Brush(L"#FFFFFF", 52));
            auto line = Horizontal(9);
            line.Children().Append(chip);
            auto text = Text(label, 13);
            text.MaxWidth(184);
            text.VerticalAlignment(VerticalAlignment::Center);
            line.Children().Append(text);
            button.Content(line);
            button.HorizontalAlignment(HorizontalAlignment::Stretch);
            button.HorizontalContentAlignment(HorizontalAlignment::Left);
            button.Padding({8, 5, 6, 5});
            button.CornerRadius({8, 8, 8, 8});
            list.Children().Append(button);
        }
        surfacePicker.SelectionChanged([this](auto const&, auto const&) {
            if (!loadingSurface && surfacePicker.SelectedIndex() >= 0)
                SelectSurface(static_cast<mica::Area>(surfacePicker.SelectedIndex()));
        });
        navigator.Children().Append(list);
        auto navigationPanel = Card(Scroll(navigator));
        navigationPanel.Padding({10, 10, 10, 10});
        Grid::SetRowSpan(navigationPanel, 2);
        workspace.Children().Append(navigationPanel);
        auto editor = Card(Scroll(BuildSurfaceEditor()));
        Grid::SetRowSpan(editor, 2);
        Grid::SetColumn(editor, 1);
        workspace.Children().Append(editor);
        workspace.SizeChanged([list, picker = surfacePicker, navigationPanel, editor, rail](auto const& sender, SizeChangedEventArgs const& args) {
            bool const compact = args.NewSize().Width < 675;
            sender.template as<Grid>().ColumnSpacing(compact ? 0 : 12);
            list.Visibility(compact ? Visibility::Collapsed : Visibility::Visible);
            picker.Visibility(compact ? Visibility::Visible : Visibility::Collapsed);
            rail.Width({compact ? 0.0 : 263.0, GridUnitType::Pixel});
            Grid::SetColumn(navigationPanel, compact ? 1 : 0);
            Grid::SetRowSpan(navigationPanel, compact ? 1 : 2);
            Grid::SetRow(editor, compact ? 1 : 0);
            Grid::SetRowSpan(editor, compact ? 1 : 2);
            editor.Margin({0, compact ? 10.0 : 0.0, 0, 0});
        });
        return workspace;
    }

    Border BuildProfileCapture()
    {
        const auto title = Tr(L"Blur Discord content behind profiles");
        auto const disclosure = Tr(L"Samples the active Discord window locally before you open a profile. "
                                   L"Windows may show a capture border. Nothing is recorded or sent.");
        profileCapture.Header(box_value(title));
        profileCapture.IsOn(false);
        profileCapture.VerticalAlignment(VerticalAlignment::Center);
        Automation::AutomationProperties::SetName(profileCapture, title);
        Automation::AutomationProperties::SetHelpText(profileCapture, disclosure);
        StackPanel details;
        details.Spacing(3);
        profileCaptureHint.FontSize(13);
        profileCaptureHint.TextWrapping(TextWrapping::Wrap);
        details.Children().Append(profileCaptureHint);
        auto privacy = Text(disclosure, 13);
        privacy.Foreground(Brush(L"#C9B6C7"));
        details.Children().Append(privacy);
        RefreshProfileCapture();
        Border panel;
        panel.CornerRadius({10, 10, 10, 10});
        panel.Padding({12, 9, 12, 9});
        panel.Background(Brush(L"#463443", 130));
        panel.Child(ResponsiveColumns(profileCapture, details, 630, 0.8));
        return panel;
    }

    void RefreshProfileCapture()
    {
        auto const available = surfaceBlur[mica::ProfileCard] > 0;
        if (!available && profileCapture.IsOn()) mica::StopProfileCapture();
        // A paused session can always be revoked, even with blur at zero.
        profileCapture.IsEnabled(available || profileCapture.IsOn());
        if (available) {
            profileCaptureHint.Text(profileCapture.IsOn() ? Tr(L"Reopen the profile to see the effect. Stops when you close Mica.")
                                                         : Tr(L"Optional. Applies only until you close Mica."));
        } else if (profileCapture.IsOn()) {
            profileCaptureHint.Text(Tr(L"Paused at 0 px. Increase profile blur to resume this session."));
        } else {
            profileCaptureHint.Text(Tr(L"Set profile blur above 0 px to enable this session-only option."));
        }
    }

    static Grid SliderRow(wchar_t const* name, Slider const& slider, FrameworkElement const& amount, double labelWidth = 46)
    {
        Grid row;
        row.ColumnSpacing(7);
        for (auto size : {GridUnitType::Auto, GridUnitType::Star, GridUnitType::Auto}) {
            ColumnDefinition column;
            column.Width({1, size});
            row.ColumnDefinitions().Append(column);
        }
        auto label = Text(name, 13);
        label.MinWidth(labelWidth);
        label.VerticalAlignment(VerticalAlignment::Center);
        row.Children().Append(label);
        if (auto text = amount.try_as<TextBlock>()) {
            text.FontSize(13);
            text.MinWidth(42);
            text.TextAlignment(TextAlignment::Right);
        }
        amount.VerticalAlignment(VerticalAlignment::Center);
        Grid::SetColumn(slider, 1);
        Grid::SetColumn(amount, 2);
        row.Children().Append(slider);
        row.Children().Append(amount);
        return row;
    }

    Grid BuildWallpaperSlider(wchar_t const* name, wchar_t const* accessibleName, WallpaperField field,
                              double minimum = 0, double maximum = 100, wchar_t const* unit = nullptr)
    {
        Slider slider;
        slider.Maximum(maximum);
        slider.Minimum(minimum);
        slider.StepFrequency(1);
        slider.Value(wallpaper.*field);
        Automation::AutomationProperties::SetName(slider, accessibleName);
        auto const suffix = unit ? unit : Tr(L"%");
        auto amount = Text(std::to_wstring(wallpaper.*field) + suffix, 13);
        slider.ValueChanged([this, field, amount, suffix](auto const&, auto const& args) {
            auto const value = static_cast<uint32_t>(std::lround(args.NewValue()));
            amount.Text(std::to_wstring(value) + suffix);
            if (wallpaper.*field == value) return; // Syncing a saved theme.
            wallpaper.*field = value;
            PositionWallpaperPreview();
            QueueLive();
        });
        wallpaperSliders.emplace_back(slider, field);
        return SliderRow(name, slider, amount, 66);
    }

    Border BuildWallpaperCard()
    {
        StackPanel settings;
        settings.Spacing(9);
        auto heading = SectionTitle(Tr(L"Background image"));
        heading.VerticalAlignment(VerticalAlignment::Center);
        auto actions = Horizontal(7);
        actions.HorizontalAlignment(HorizontalAlignment::Right);
        chooseWallpaper = IconAction(L"\uE8B9", Tr(L"Choose image"), [this] {
            Run([this] {
                auto const path = SelectFile(WindowHandle(), false, {}, FileKind::Background);
                if (path) ImportWallpaper(*path, mica::AppData() / L"backgrounds");
            });
        }, true);
        Automation::AutomationProperties::SetName(chooseWallpaper, Tr(L"Choose background image"));
        actions.Children().Append(chooseWallpaper);
        resetWallpaper = IconAction(L"\uE72C", Tr(L"Reset blur, zoom and position"), [this] {
            mica::BackgroundStyle defaults;
            defaults.asset = wallpaper.asset;
            defaults.opacity = wallpaper.opacity;
            wallpaper = defaults;
            SyncWallpaperSliders();
            QueueLive();
        });
        actions.Children().Append(resetWallpaper);
        removeWallpaper = IconAction(L"\uE711", Tr(L"Remove background image"), [this] {
            SetWallpaper({});
            QueueLive();
        });
        actions.Children().Append(removeWallpaper);
        settings.Children().Append(ResponsiveColumns(heading, actions, 495));

        using Style = mica::BackgroundStyle;
        StackPanel controls;
        controls.Spacing(3);
        controls.Children().Append(BuildWallpaperSlider(Tr(L"Opacity"), Tr(L"Background image opacity"), &Style::opacity));
        auto blur = BuildWallpaperSlider(Tr(L"Blur"), Tr(L"Background image blur in pixels"), &Style::blur, 0, 40, L" px");
        auto zoom = BuildWallpaperSlider(L"Zoom", Tr(L"Background image zoom"), &Style::zoom, 100, 300);
        controls.Children().Append(ResponsiveColumns(blur, zoom, 460));
        auto horizontal = BuildWallpaperSlider(L"Horizontal", Tr(L"Background image horizontal position"), &Style::positionX);
        auto vertical = BuildWallpaperSlider(L"Vertical", Tr(L"Background image vertical position"), &Style::positionY);
        controls.Children().Append(ResponsiveColumns(horizontal, vertical, 460));

        Border preview;
        preview.Height(126);
        preview.VerticalAlignment(VerticalAlignment::Center);
        preview.CornerRadius({10, 10, 10, 10});
        preview.Background(Brush(L"#1C1722"));
        preview.BorderBrush(Brush(L"#514155"));
        preview.BorderThickness({1, 1, 1, 1});
        Grid image;
        image.CornerRadius({9, 9, 9, 9});
        wallpaperViewport.SizeChanged([this](auto const&, SizeChangedEventArgs const& args) {
            Media::RectangleGeometry clip;
            clip.Rect({0, 0, args.NewSize().Width, args.NewSize().Height});
            wallpaperViewport.Clip(clip);
            PositionWallpaperPreview();
        });
        wallpaperPreview.Stretch(Media::Stretch::Fill);
        wallpaperPreview.ImageOpened([this](auto const&, auto const&) { PositionWallpaperPreview(); });
        wallpaperViewport.Children().Append(wallpaperPreview);
        image.Children().Append(wallpaperViewport);
        wallpaperPlaceholder.HorizontalAlignment(HorizontalAlignment::Center);
        wallpaperPlaceholder.VerticalAlignment(VerticalAlignment::Center);
        wallpaperPlaceholder.Foreground(Brush(L"#C9B6C7"));
        wallpaperPlaceholder.FontSize(13);
        image.Children().Append(wallpaperPlaceholder);
        preview.Child(image);
        settings.Children().Append(ResponsiveColumns(controls, preview, 680, 2.25));
        wallpaperHint.FontSize(13);
        wallpaperHint.TextWrapping(TextWrapping::Wrap);
        wallpaperHint.Foreground(Brush(L"#C9B6C7"));
        settings.Children().Append(wallpaperHint);
        return Card(settings);
    }

    Border BuildFrameCard()
    {
        StackPanel frame;
        frame.Spacing(11);
        frame.Children().Append(SectionTitle(Tr(L"Window frame")));

        borderMode.Header(box_value(Tr(L"Border")));
        borderMode.Width(125);
        for (auto label : {Tr(L"Default"), Tr(L"Custom color"), Tr(L"Hidden")}) {
            borderMode.Items().Append(box_value(label));
        }
        borderPicker.IsAlphaEnabled(false);
        borderPicker.IsHexInputVisible(true);
        Flyout borderFlyout;
        borderFlyout.Content(borderPicker);
        borderSwatch.Flyout(borderFlyout);
        borderSwatch.Width(89);
        borderSwatch.VerticalAlignment(VerticalAlignment::Bottom);
        Automation::AutomationProperties::SetName(borderSwatch, Tr(L"Window border color"));
        ToolTipService::SetToolTip(borderSwatch, box_value(Tr(L"Window border color")));
        auto border = Horizontal(8);
        border.Children().Append(borderMode);
        border.Children().Append(borderSwatch);
        cornerMode.Header(box_value(Tr(L"Corners")));
        Automation::AutomationProperties::SetName(borderMode, Tr(L"Window border"));
        Automation::AutomationProperties::SetName(cornerMode, Tr(L"Window corners"));
        for (auto label : {Tr(L"Default"), Tr(L"Square"), Tr(L"Small radius"), Tr(L"Rounded")}) {
            cornerMode.Items().Append(box_value(label));
        }
        auto settings = ResponsiveColumns(border, cornerMode, 375, 1.65);

        StackPanel sample;
        sample.Spacing(13);
        auto titleBar = Horizontal(11);
        titleBar.HorizontalAlignment(HorizontalAlignment::Right);
        for (auto glyph : {L"\uE921", L"\uE922", L"\uE8BB"}) {
            auto control = Icon(glyph);
            control.FontSize(9);
            control.Foreground(Brush(L"#D2C7D7"));
            titleBar.Children().Append(control);
        }
        sample.Children().Append(titleBar);
        auto firstLine = Horizontal(9);
        for (auto width : {39.0, 92.0}) {
            Border panel;
            panel.Width(width);
            panel.Height(42);
            panel.CornerRadius({4, 4, 4, 4});
            panel.Background(Brush(width < 50 ? L"#312834" : L"#251F2B"));
            firstLine.Children().Append(panel);
        }
        sample.Children().Append(firstLine);
        framePreview.Child(sample);
        framePreview.Background(Brush(L"#1C1722"));
        framePreview.BorderThickness({1, 1, 1, 1});
        framePreview.Padding({15, 13, 15, 13});
        framePreview.HorizontalAlignment(HorizontalAlignment::Center);
        framePreview.VerticalAlignment(VerticalAlignment::Center);
        framePreview.IsHitTestVisible(false);
        frame.Children().Append(ResponsiveColumns(settings, framePreview, 465));

        borderMode.SelectionChanged([this](auto const&, auto const&) { ChangeFramePreview(); });
        cornerMode.SelectionChanged([this](auto const&, auto const&) { ChangeFramePreview(); });
        borderPicker.ColorChanged([this](auto const&, auto const&) { ChangeFramePreview(); });
        return Card(frame);
    }

    Border BuildHomeIconCard()
    {
        StackPanel card;
        card.Spacing(10);
        card.Children().Append(SectionTitle(Tr(L"Discord Home icon")));
        auto actions = Horizontal(8);
        for (auto label : {Tr(L"Discord logo"), Tr(L"Animated flame"), Tr(L"Custom image")}) homeIconMode.Items().Append(box_value(label));
        Automation::AutomationProperties::SetName(homeIconMode, Tr(L"Discord Home icon"));
        homeIconMode.SelectionChanged([this](auto const&, auto const&) {
            if (homeIconMode.SelectedIndex() < 0) return;
            homeIcon.mode = static_cast<mica::HomeIconMode>(homeIconMode.SelectedIndex());
            RefreshHomeIconHint();
            QueueLive();
        });
        actions.Children().Append(homeIconMode);
        actions.Children().Append(IconAction(L"\uE8B9", Tr(L"Choose image"), [this] {
            Run([this] {
                auto const path = SelectFile(WindowHandle(), false, {}, FileKind::HomeIcon);
                if (!path) return;
                auto icon = mica::StoreIcon(mica::AppData() / L"icons", mica::ReadIconBytes(*path));
                icon.rgb = homeIcon.rgb;
                SetHomeIcon(icon);
                QueueLive();
            });
        }, true));
        card.Children().Append(actions);
        homeIconHint.FontSize(13);
        homeIconHint.Foreground(Brush(L"#C9B6C7"));
        homeIconHint.TextWrapping(TextWrapping::Wrap);
        card.Children().Append(homeIconHint);
        return Card(card);
    }

    UIElement BuildSettings()
    {
        auto page = Page(Tr(L"Settings"), Tr(L"Manage Windows shortcuts, diagnostics and app updates."));
        language.Header(box_value(Tr(L"Language")));
        Automation::AutomationProperties::SetName(language, Tr(L"Language"));
        language.MinWidth(240);
        for (auto const label : {Tr(L"System default"), L"Français", L"English"}) {
            language.Items().Append(box_value(label));
        }
        language.SelectedIndex(static_cast<int>(preference));
        language.SelectionChanged([this](auto const&, auto const&) {
            auto const selected = language.SelectedIndex();
            if (closed || selected < 0 || selected == static_cast<int>(preference)) return;
            auto lifetime = shared_from_this();
            auto const changed = Run([&] { changeLanguage(static_cast<Preference>(selected)); });
            if (!changed) language.SelectedIndex(static_cast<int>(preference));
        });
        page.Children().Append(Card(language));

        StackPanel updates;
        updates.Spacing(9);
        updates.Children().Append(Text(Tr(L"App updates"), 21));
        updateText.Text(Tr(L"Checking for updates…"));
        updateText.TextWrapping(TextWrapping::Wrap);
        updates.Children().Append(updateText);
        auto actions = Horizontal(9);
        checkButton = Action(Tr(L"Check for updates"), [this] { CheckUpdates(true); });
        installButton = Action(Tr(L"Download and install"), [this] { InstallUpdate(); });
        installButton.Visibility(Visibility::Collapsed);
        updateProgress.Width(22);
        updateProgress.Height(22);
        updateProgress.Visibility(Visibility::Collapsed);
        actions.Children().Append(checkButton);
        actions.Children().Append(installButton);
        actions.Children().Append(updateProgress);
        updates.Children().Append(actions);
        page.Children().Append(Card(updates));

        StackPanel shortcuts;
        shortcuts.Spacing(8);
        shortcuts.Children().Append(Text(Tr(L"Windows launch options"), 21));
        shortcuts.Children().Append(Action(Tr(L"Create desktop and Start menu shortcuts"), [this] {
            Run(mica::CreateShortcuts, Tr(L"Mica shortcuts created."));
        }));
        startup.Header(box_value(Tr(L"Open themed Discord when signing in")));
        redirect.Header(box_value(Tr(L"Use the Discord shortcut in my Start menu")));
        Run([this] {
            startup.IsOn(mica::StartAtSignIn());
            redirect.IsOn(mica::UsesDiscordShortcut());
        });
        startup.Toggled([this](auto const&, auto const&) {
            Toggle(startup, mica::SetStartAtSignIn, Tr(L"Windows sign-in setting updated."));
        });
        redirect.Toggled([this](auto const&, auto const&) {
            Toggle(redirect, mica::RedirectDiscordShortcut, Tr(L"Discord Start menu shortcut updated."));
        });
        shortcuts.Children().Append(startup);
        shortcuts.Children().Append(redirect);
        page.Children().Append(Card(shortcuts));

        StackPanel diagnostics;
        diagnostics.Spacing(8);
        diagnostics.Children().Append(Text(L"Diagnostics", 21));
        diagnostics.Children().Append(Action(Tr(L"Open theme files and launch logs"), [this] { Run(mica::OpenDataFolder); }));
        page.Children().Append(Card(diagnostics));
        return Scroll(page);
    }

    void RefreshClients(bool force = false)
    {
        try {
            auto detected = mica::ScanClients();
            if (!force && clients == detected) return;
            clients = std::move(detected);
            clientCount.Text(clients.empty() ? std::wstring(Tr(L"No Discord installations found")) :
                Format(clients.size() == 1 ? L"{} Discord client found" : L"{} Discord clients found", clients.size()));
            if (!configuring) {
                clientHint.Text(clients.empty() ? Tr(L"Install Discord, then scan again.") :
                    Tr(L"Effects are applied when the selected client opens through its official launcher."));
            }
            clientRows.Children().Clear();
            for (auto const& client : clients) clientRows.Children().Append(ClientCard(client));
            std::wstring missing;
            for (auto channel : mica::DiscordChannels) {
                if (std::ranges::any_of(clients, [channel](auto const& entry) { return entry.channel == channel; })) continue;
                if (!missing.empty()) missing += L", ";
                missing += mica::ChannelLabel(channel);
            }
            if (!missing.empty() && !clients.empty()) {
                auto note = Text(Format(L"Not installed · {}", missing), 13);
                note.Foreground(Brush(L"#BCAABF"));
                note.Margin({5, 3, 0, 3});
                clientRows.Children().Append(note);
            }
        } catch (hresult_error const& error) {
            clientHint.Text(LocalizedMessage(error.message()));
        } catch (std::exception const& error) {
            clientHint.Text(to_hstring(error.what()));
        }
    }

    Border ClientCard(mica::DiscordClient const& client)
    {
        using mica::ClientState;
        auto const index = static_cast<size_t>(client.state);
        const std::array names{L"", Tr(L" · No effects"), Tr(L" · Applying effects"), Tr(L" · Mica active"), Tr(L" · Window effects only"), L" · Electron"};
        constexpr std::array colors{L"#B39BB8", L"#F4BD81", L"#FFA664", L"#84E2BC", L"#F7D49A", L"#F4BD81"};
        StackPanel body;
        body.Spacing(10);
        Grid titleRow;
        titleRow.ColumnDefinitions().Append(ColumnDefinition());
        ColumnDefinition stateColumn;
        stateColumn.Width({1, GridUnitType::Auto});
        titleRow.ColumnDefinitions().Append(stateColumn);
        auto title = Text(hstring(mica::ChannelLabel(client.channel)) + L"   " + client.build, 19);
        title.FontWeight({630});
        titleRow.Children().Append(title);
        auto badge = Horizontal(7);
        badge.VerticalAlignment(VerticalAlignment::Center);
        Shapes::Ellipse light;
        light.Width(8);
        light.Height(8);
        light.Fill(Brush(colors.at(index)));
        light.VerticalAlignment(VerticalAlignment::Center);
        badge.Children().Append(light);
        auto state = Text(std::wstring(client.state == ClientState::Closed ? Tr(L"Closed") : client.visible ? Tr(L"Open") : Tr(L"Running in background"))
                          + names.at(index), 13);
        state.Foreground(Brush(colors.at(index)));
        state.VerticalAlignment(VerticalAlignment::Center);
        badge.Children().Append(state);
        Grid::SetColumn(badge, 1);
        titleRow.Children().Append(badge);
        body.Children().Append(titleRow);

        auto location = Text(client.launcher.native(), 13);
        location.FontFamily(Media::FontFamily(L"Cascadia Mono"));
        location.Foreground(Brush(L"#CAB9CB"));
        body.Children().Append(location);
        auto actions = Horizontal(8);
        auto const channel = client.channel;
        auto launch = Action(Tr(L"Open Discord"), [this, channel] { Run([channel] { mica::OpenDiscord(channel); }); });
        auto install = Action(client.configured ? Tr(L"Restart with effects") : Tr(L"Install effects"), [this, channel] { ChangeClient(channel, true); });
        Accent(install);
        install.IsEnabled(!configuring);
        launch.IsEnabled(!configuring);
        actions.Children().Append(install);
        actions.Children().Append(launch);
        if (client.configured) {
            auto remove = Action(Tr(L"Remove effects"), [this, channel] { ChangeClient(channel, false); });
            remove.IsEnabled(!configuring);
            actions.Children().Append(remove);
            auto registered = Text(client.state == ClientState::Electron ? Tr(L"Applies when Phoenix opens") : Tr(L"Effects installed"), 12);
            registered.Foreground(Brush(L"#C4ADE2"));
            registered.VerticalAlignment(VerticalAlignment::Center);
            registered.Margin({5, 0, 0, 0});
            actions.Children().Append(registered);
        }
        body.Children().Append(actions);
        return Card(body);
    }

    fire_and_forget ChangeClient(mica::DiscordChannel channel, bool enable)
    {
        auto lifetime = shared_from_this();
        if (configuring) co_return; // Restart with the saved look, never an unfinished preview.
        configuring = true;
        language.IsEnabled(false);
        setupProgress.Visibility(Visibility::Visible);
        setupProgress.IsActive(true);
        completion.Visibility(Visibility::Collapsed);
        clientHint.Text(enable ? Tr(L"Waiting for Discord to finish starting, then restarting with your theme…")
                               : Tr(L"Waiting for Discord to finish starting, then removing the effects…"));
        RefreshClients(true);
        apartment_context ui;
        hstring failure;
        co_await resume_background();
        auto const apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        try {
            if (apartment != RPC_E_CHANGED_MODE) check_hresult(apartment);
            mica::ConfigureDiscord(channel, enable);
        } catch (hresult_error const& error) { failure = error.message(); }
        catch (std::exception const& error) { failure = to_hstring(error.what()); }
        if (SUCCEEDED(apartment)) CoUninitialize();
        co_await ui;
        if (closed) co_return;
        configuring = false;
        language.IsEnabled(!installingUpdate);
        setupProgress.IsActive(false);
        setupProgress.Visibility(Visibility::Collapsed);
        RefreshClients(true);
        if (!failure.empty()) {
            SetStatus(failure, InfoBarSeverity::Error);
        } else if (enable) {
            auto const match = std::ranges::find(clients, channel, &mica::DiscordClient::channel);
            auto const limited = match != clients.end() && match->state == mica::ClientState::WindowOnly;
            completionTitle.Text(limited ? Tr(L"Windows effects installed") : Tr(L"Mica is live"));
            auto const channelName = hstring(mica::ChannelLabel(channel));
            completionDetail.Text(Format(limited ? L"{} restarted with Windows effects. This renderer does not support native surfaces."
                                                 : L"{} restarted through its official launcher.", std::wstring_view(channelName)));
            completion.Visibility(Visibility::Visible);
            Reveal(completion, animate);
            mica::motion::Celebrate(completionStage, completionFlame, animate);
        } else {
            SetStatus(hstring(Format(L"Effects removed from {}.", mica::ChannelLabel(channel))), InfoBarSeverity::Success);
        }
    }

    std::filesystem::path ProfilePath() { return mica::AppData() / L"profile.json"; }
    std::filesystem::path ThemesPath() { return mica::AppData() / L"themes.json"; }

    void RefreshThemePicker()
    {
        refreshingThemes = true;
        themePicker.Items().Clear();
        themePicker.Items().Append(box_value(Tr(L"Current editor")));
        for (auto const& theme : themes) themePicker.Items().Append(box_value(hstring(theme.name)));
        themePicker.SelectedIndex(themeSelection + 1);
        refreshingThemes = false;
        themeActions.Visibility(themeSelection >= 0 ? Visibility::Visible : Visibility::Collapsed);
        themeHint.Text(themeSelection < 0 ? Tr(L"Preview edits live. Apply to keep them at startup.")
                                          : Tr(L"Save changes to update your selected theme."));
    }

    void RefreshPalette()
    {
        auto const profile = CurrentProfile();
        auto const match = std::ranges::find_if(mica::Presets, [&](auto const& item) { return profile.MatchesPreset(item); });
        auto const saved = match == mica::Presets.end() && themeSelection >= 0 &&
                           themes.at(themeSelection).profile.palette == profile.palette;
        auto const label = saved ? hstring(themes.at(themeSelection).name) : hstring(Tr(L"Custom"));
        if (unbox_value<hstring>(preset.Items().GetAt(0)) != label) preset.Items().SetAt(0, box_value(label));
        preset.SelectedIndex(match == mica::Presets.end() ? 0 : static_cast<int>(match - mica::Presets.begin()) + 1);
    }

    void ActivateTheme(int selected)
    {
        auto const profile = selected < 0 ? mica::LoadStartupProfile(ProfilePath()).custom : themes.at(selected).profile;
        mica::SaveProfile(ProfilePath(), profile, selected < 0 ? std::wstring_view{} : themes.at(selected).name);
        themeSelection = selected;
        SetEditor(profile);
        RefreshThemePicker();
        RefreshPalette();
        SendPreview(profile);
    }

    void StoreThemes(std::vector<mica::Theme> updated, int selected, bool rename = false)
    {
        bool const renameActive = rename && mica::LoadStartupProfile(ProfilePath()).SelectedIndex(themes) == selected;
        mica::SaveThemes(ThemesPath(), themes, updated);
        themes = std::move(updated);
        if (rename) {
            RefreshThemePicker();
            RefreshPalette();
            // A rename must not save or discard any uncommitted edits.
            if (renameActive) mica::SaveProfile(ProfilePath(), themes.at(selected).profile, themes.at(selected).name);
        } else {
            try {
                ActivateTheme(selected);
            } catch (...) {
                // The library has already changed. In particular a deleted
                // item can no longer be indexed even if the startup write failed.
                if (selected < 0) themeSelection = -1;
                RefreshThemePicker();
                throw;
            }
        }
    }

    ContentDialog Dialog(hstring const& title, hstring const& confirm)
    {
        ContentDialog dialog;
        dialog.XamlRoot(root.XamlRoot());
        dialog.Title(box_value(title));
        dialog.PrimaryButtonText(confirm);
        dialog.CloseButtonText(Tr(L"Cancel"));
        dialog.DefaultButton(ContentDialogButton::Primary);
        return dialog;
    }

    fire_and_forget SelectTheme(int selected)
    {
        auto lifetime = shared_from_this();
        if (selected < -1 || selected == themeSelection || selected >= static_cast<int>(themes.size())) co_return;
        try {
            if (themeSelection >= 0 && CurrentProfile() != themes.at(themeSelection).profile) {
                auto dialog = Dialog(Tr(L"Switch themes?"), Tr(L"Discard edits"));
                dialog.Content(Text(Tr(L"The current theme has unsaved edits.")));
                auto const choice = co_await dialog.ShowAsync();
                if (closed) co_return;
                if (choice != ContentDialogResult::Primary) { RefreshThemePicker(); co_return; }
            }
            ActivateTheme(selected);
        } catch (hresult_error const& error) { RefreshThemePicker(); SetStatus(error.message(), InfoBarSeverity::Error); }
        catch (std::exception const& error) { RefreshThemePicker(); SetStatus(to_hstring(error.what()), InfoBarSeverity::Error); }
    }

    fire_and_forget NameTheme(bool rename)
    {
        auto lifetime = shared_from_this();
        auto const selected = themeSelection;
        if (rename && selected < 0) co_return;
        try {
            auto dialog = Dialog(rename ? Tr(L"Rename theme") : Tr(L"Create a theme"), rename ? Tr(L"Rename") : Tr(L"Create"));
            TextBox name;
            name.Header(box_value(Tr(L"Theme name")));
            name.MaxLength(64);
            if (rename) name.Text(themes.at(selected).name);
            else name.PlaceholderText(Tr(L"e.g. Amber Night"));
            dialog.Content(name);
            auto const result = co_await dialog.ShowAsync();
            if (closed || result != ContentDialogResult::Primary) co_return;
            Run([&] {
                auto value = mica::ThemeName(name.Text());
                for (size_t i = 0; i < themes.size(); ++i) {
                    if (rename && static_cast<int>(i) == selected) continue;
                    if (mica::SameThemeName(themes[i].name, value)) throw hresult_error(E_INVALIDARG, L"A theme already uses that name.");
                }
                auto updated = themes;
                if (rename) {
                    updated.at(selected).name = std::move(value);
                    StoreThemes(std::move(updated), selected, true);
                } else {
                    updated.push_back({std::move(value), CurrentProfile()});
                    auto const index = static_cast<int>(updated.size()) - 1;
                    StoreThemes(std::move(updated), index);
                }
            }, rename ? Tr(L"Theme renamed.") : Tr(L"Theme created."));
        } catch (hresult_error const& error) { SetStatus(error.message(), InfoBarSeverity::Error); }
    }

    void SaveTheme()
    {
        if (themeSelection < 0) return;
        Run([this] {
            auto updated = themes;
            updated.at(themeSelection).profile = CurrentProfile();
            StoreThemes(std::move(updated), themeSelection);
        }, Tr(L"Changes saved to your theme library."));
    }

    fire_and_forget DeleteTheme()
    {
        auto lifetime = shared_from_this();
        auto const selected = themeSelection;
        if (selected < 0) co_return;
        try {
            auto dialog = Dialog(Tr(L"Delete theme?"), Tr(L"Delete"));
            dialog.Content(Text(Format(L"Remove “{}” and return to your last custom settings?", themes.at(selected).name)));
            auto const result = co_await dialog.ShowAsync();
            if (closed || result != ContentDialogResult::Primary) co_return;
            Run([this, selected] {
                auto updated = themes;
                updated.erase(updated.begin() + selected);
                StoreThemes(std::move(updated), -1);
            }, Tr(L"Theme deleted."));
        } catch (hresult_error const& error) { SetStatus(error.message(), InfoBarSeverity::Error); }
    }

    void Import()
    {
        Run([this] {
            auto const path = SelectFile(WindowHandle(), false);
            if (!path) return;
            auto theme = mica::ImportTheme(*path, mica::AppData() / L"icons");
            auto const base = theme.name;
            for (int copy = 2; std::ranges::any_of(themes, [&](auto const& saved) { return mica::SameThemeName(saved.name, theme.name); }); ++copy) {
                auto const suffix = L" (" + std::to_wstring(copy) + L")";
                theme.name = base.substr(0, 64 - suffix.size()) + suffix;
            }
            auto updated = themes;
            updated.push_back(theme);
            auto const index = static_cast<int>(updated.size()) - 1;
            StoreThemes(std::move(updated), index);
            SetStatus(Tr(L"Theme imported into your library."), InfoBarSeverity::Success);
        });
    }

    void Export()
    {
        if (themeSelection < 0) return;
        Run([this] {
            auto const theme = mica::Theme{themes.at(themeSelection).name, CurrentProfile()};
            auto const path = SelectFile(WindowHandle(), true, theme.name);
            if (!path) return;
            mica::ExportTheme(*path, theme, mica::AppData() / L"icons");
            SetStatus(Tr(L"Theme exported."), InfoBarSeverity::Success);
        });
    }

    HWND WindowHandle()
    {
        HWND hwnd{};
        check_hresult(window.as<IWindowNative>()->get_WindowHandle(&hwnd));
        return hwnd;
    }

    UIElement BuildSurfaceEditor()
    {
        StackPanel editor;
        editor.Spacing(10);
        editor.Margin({0, 0, 6, 0});
        Grid header;
        header.ColumnDefinitions().Append(ColumnDefinition());
        ColumnDefinition end;
        end.Width({1, GridUnitType::Auto});
        header.ColumnDefinitions().Append(end);
        surfaceTitle = SectionTitle(L"");
        surfaceTitle.VerticalAlignment(VerticalAlignment::Center);
        header.Children().Append(surfaceTitle);
        auto reset = IconAction(L"\uE72C", Tr(L"Reset this surface"), [this] {
            editorPalette[selectedArea] = selectedArea == mica::DiscordAccent
                ? mica::DefaultDiscordAccent : mica::Ember.palette[selectedArea];
            surfaceBlur[selectedArea] = 0;
            LoadSurface();
            QueueLive();
        });
        Grid::SetColumn(reset, 1);
        header.Children().Append(reset);
        editor.Children().Append(header);
        surfaceNote.FontSize(13);
        surfaceNote.Foreground(Brush(L"#C9B6C7"));
        surfaceNote.TextWrapping(TextWrapping::Wrap);
        editor.Children().Append(surfaceNote);

        Grid samples;
        samples.Height(88);
        samples.ColumnSpacing(6);
        ColumnDefinition opaque;
        opaque.Width({3, GridUnitType::Star});
        samples.ColumnDefinitions().Append(opaque);
        samples.ColumnDefinitions().Append(ColumnDefinition());
        Border checker;
        checker.CornerRadius({12, 12, 12, 12});
        fillPreview.CornerRadius(checker.CornerRadius());
        opacityPreview.CornerRadius(checker.CornerRadius());
        ToolTipService::SetToolTip(fillPreview, box_value(Tr(L"Full color")));
        ToolTipService::SetToolTip(checker, box_value(Tr(L"With surface opacity")));
        checker.Child(opacityPreview);
        checker.SizeChanged([](auto const& sender, SizeChangedEventArgs const& args) {
            auto const size = args.NewSize();
            if (size.Width <= 0 || size.Height <= 0) return;
            sender.template as<Border>().Background(mica::ui::CheckerBrush(
                static_cast<int>(std::ceil(size.Width)), static_cast<int>(std::ceil(size.Height))));
        });
        Grid::SetColumn(checker, 1);
        samples.Children().Append(fillPreview);
        samples.Children().Append(checker);
        samples.SizeChanged([this](auto const&, auto const&) { PaintPreview(); });
        editor.Children().Append(samples);

        constexpr std::array modes{L"Solid", L"Linear", L"Radial"};
        modeRow.ColumnSpacing(4);
        for (size_t i = 0; i < modes.size(); ++i) {
            modeRow.ColumnDefinitions().Append(ColumnDefinition());
            auto& button = fillButtons[i];
            button = Action(Tr(modes[i]), [this, i] {
                editorPalette[selectedArea].mode = static_cast<mica::FillMode>(i);
                LoadSurface();
                QueueLive();
            });
            button.HorizontalAlignment(HorizontalAlignment::Stretch);
            button.MinHeight(36);
            Grid::SetColumn(button, static_cast<int>(i));
            modeRow.Children().Append(button);
        }
        editor.Children().Append(modeRow);

        colorRow.ColumnSpacing(8);
        for (auto unit : {GridUnitType::Star, GridUnitType::Auto, GridUnitType::Star}) {
            ColumnDefinition column;
            column.Width({1, unit});
            colorRow.ColumnDefinitions().Append(column);
        }
        for (size_t i = 0; i < colorButtons.size(); ++i) {
            auto& picker = colorPickers[i];
            picker.IsAlphaEnabled(false);
            picker.IsHexInputVisible(true);
            picker.ColorChanged([this, i](auto const&, auto const& args) {
                if (loadingSurface) return;
                auto& entry = editorPalette[selectedArea];
                (i == 0 ? entry.rgb : entry.rgbB) = Rgb(args.NewColor());
                PaintEndpoint(i);
                PaintPreview();
                QueueLive();
            });
            auto& button = colorButtons[i];
            button.HorizontalAlignment(HorizontalAlignment::Stretch);
            button.Height(45);
            button.CornerRadius({9, 9, 9, 9});
            Flyout flyout;
            flyout.Content(picker);
            button.Flyout(flyout);
            Grid::SetColumn(button, static_cast<int>(i * 2));
            colorRow.Children().Append(button);
        }
        swapColors = IconAction(L"\uE8AB", Tr(L"Swap colors"), [this] {
            auto& entry = editorPalette[selectedArea];
            std::swap(entry.rgb, entry.rgbB);
            LoadSurface();
            QueueLive();
        });
        Grid::SetColumn(swapColors, 1);
        colorRow.Children().Append(swapColors);
        editor.Children().Append(colorRow);

        angleSlider.Maximum(360);
        angleSlider.LargeChange(15);
        angleValue.Minimum(0);
        angleValue.Maximum(360);
        angleValue.SmallChange(1);
        angleValue.LargeChange(15);
        // Leave room for three digits and WinUI's focused clear button.
        // The slider already supplies a second way to adjust the value.
        angleValue.Width(96);
        angleValue.SpinButtonPlacementMode(NumberBoxSpinButtonPlacementMode::Hidden);
        Automation::AutomationProperties::SetName(angleValue, Tr(L"Gradient angle in degrees"));
        angleValue.ValueChanged([this](auto const&, auto const& args) {
            if (loadingSurface) return;
            auto const degrees = std::isfinite(args.NewValue()) ? std::round(args.NewValue()) : angleSlider.Value();
            angleSlider.Value(degrees);
            if (angleValue.Value() != degrees) angleValue.Value(degrees);
        });
        opacitySlider.Maximum(100);
        blurSlider.Maximum(40);
        for (auto const& slider : {angleSlider, opacitySlider, blurSlider}) slider.StepFrequency(1);
        Automation::AutomationProperties::SetName(angleSlider, Tr(L"Gradient angle"));
        Automation::AutomationProperties::SetHelpText(blurSlider,
            Tr(L"Background blur in pixels. Set to zero to turn it off for this surface."));
        angleSlider.ValueChanged([this](auto const&, auto const& args) {
            if (loadingSurface) return;
            editorPalette[selectedArea].angle = static_cast<uint32_t>(std::lround(args.NewValue()));
            PaintPreview();
            QueueLive();
        });
        opacitySlider.ValueChanged([this](auto const&, auto const& args) {
            if (loadingSurface) return;
            editorPalette[selectedArea].opacity = static_cast<uint32_t>(std::lround(args.NewValue()));
            PaintPreview();
            QueueLive();
        });
        blurSlider.ValueChanged([this](auto const&, auto const& args) {
            if (loadingSurface) return;
            surfaceBlur[selectedArea] = static_cast<uint32_t>(std::lround(args.NewValue()));
            blurValue.Text(std::to_wstring(surfaceBlur[selectedArea]) + L" px");
            if (selectedArea == mica::ProfileCard) RefreshProfileCapture();
            QueueLive();
        });
        angleRow = SliderRow(Tr(L"Angle (°)"), angleSlider, angleValue, 62);
        blurRow = SliderRow(Tr(L"Blur"), blurSlider, blurValue, 62);
        editor.Children().Append(angleRow);
        editor.Children().Append(SliderRow(Tr(L"Opacity"), opacitySlider, opacityValue, 62));
        editor.Children().Append(blurRow);
        protectChatText.Header(box_value(Tr(L"Keep chat text readable")));
        Automation::AutomationProperties::SetHelpText(protectChatText,
            Tr(L"Adds a dark layer behind messages and usernames when the main content is translucent."));
        editor.Children().Append(protectChatText);
        capturePanel = BuildProfileCapture();
        editor.Children().Append(capturePanel);
        return editor;
    }

    void PaintEndpoint(size_t index)
    {
        auto const& style = editorPalette[selectedArea];
        auto const color = Color(mica::FormatRgb(index == 0 ? style.rgb : style.rgbB));
        auto const& button = colorButtons[index];
        auto const label = style.mode == mica::FillMode::Solid ? Tr(L"Color")
                         : index == 0 ? Tr(L"Color A") : Tr(L"Color B");
        PaintSwatch(button, color);
        auto const caption = std::wstring(label) + L"   " + Hex(color);
        button.Content(box_value(caption));
        Automation::AutomationProperties::SetName(button, caption);
    }

    void PaintChip(size_t index)
    {
        surfaceChips[index].Background(mica::ui::FillBrush(editorPalette[index], 22, 22, false));
    }

    void PaintPreview()
    {
        auto const& style = editorPalette[selectedArea];
        fillPreview.Background(mica::ui::FillBrush(style, fillPreview.ActualWidth(), fillPreview.ActualHeight(), false));
        opacityPreview.Background(mica::ui::FillBrush(style, opacityPreview.ActualWidth(), opacityPreview.ActualHeight(), true));
        PaintChip(selectedArea);
        opacityValue.Text(std::to_wstring(style.opacity) + Tr(L"%"));
        if (angleValue.Value() != style.angle) angleValue.Value(style.angle);
    }

    void SelectSurface(mica::Area area)
    {
        if (selectedArea == area) return;
        selectedArea = area;
        LoadSurface();
        Reveal(fillPreview, animate);
    }

    void LoadSurface()
    {
        loadingSurface = true;
        auto const& style = editorPalette[selectedArea];
        auto const label = Tr(SurfaceLabels[selectedArea]);
        surfaceTitle.Text(label);
        surfacePicker.SelectedIndex(static_cast<int>(selectedArea));
        for (size_t i = 0; i < surfaceButtons.size(); ++i) Highlight(surfaceButtons[i], i == selectedArea);
        for (size_t i = 0; i < fillButtons.size(); ++i) Highlight(fillButtons[i], i == static_cast<size_t>(style.mode));
        auto const gradient = style.mode != mica::FillMode::Solid;
        auto const supported = mica::SupportsGradient(selectedArea);
        modeRow.Visibility(supported ? Visibility::Visible : Visibility::Collapsed);
        surfaceNote.Visibility(supported ? Visibility::Collapsed : Visibility::Visible);
        surfaceNote.Text(selectedArea == mica::Shadows ? Tr(L"0% hides shadows") : Tr(L"Buttons, banners and highlights"));
        Grid::SetColumnSpan(colorButtons[0], gradient ? 1 : 3);
        colorButtons[1].Visibility(gradient ? Visibility::Visible : Visibility::Collapsed);
        swapColors.Visibility(colorButtons[1].Visibility());
        angleRow.Visibility(style.mode == mica::FillMode::Linear ? Visibility::Visible : Visibility::Collapsed);
        blurRow.Visibility(selectedArea == mica::DiscordAccent ? Visibility::Collapsed : Visibility::Visible);
        protectChatText.Visibility(selectedArea == mica::Chat ? Visibility::Visible : Visibility::Collapsed);
        capturePanel.Visibility(selectedArea == mica::ProfileCard ? Visibility::Visible : Visibility::Collapsed);
        colorPickers[0].Color(Color(mica::FormatRgb(style.rgb)));
        colorPickers[1].Color(Color(mica::FormatRgb(style.rgbB)));
        PaintEndpoint(0);
        PaintEndpoint(1);
        Automation::AutomationProperties::SetName(opacitySlider, Format(L"{} opacity", label));
        Automation::AutomationProperties::SetName(blurSlider, Format(L"{} blur", label));
        angleSlider.Value(style.angle);
        opacitySlider.Value(style.opacity);
        blurSlider.Value(surfaceBlur[selectedArea]);
        blurValue.Text(std::to_wstring(surfaceBlur[selectedArea]) + L" px");
        PaintPreview();
        RefreshProfileCapture();
        loadingSurface = false;
    }

    void LoadPalette()
    {
        for (size_t i = 0; i < editorPalette.size(); ++i) PaintChip(i);
        LoadSurface();
    }

    void ApplyPreset(mica::PalettePreset const& item)
    {
        editorPalette = item.palette;
        LoadPalette();
        auto icon = homeIcon;
        icon.mode = mica::HomeIconMode::Flame;
        icon.rgb = item.flame;
        SetHomeIcon(icon);
        QueueLive();
    }

    mica::FrameStyle CurrentFrame() const
    {
        return {static_cast<mica::BorderMode>(std::max(0, borderMode.SelectedIndex())),
                static_cast<mica::CornerMode>(std::max(0, cornerMode.SelectedIndex())),
                Rgb(borderPicker.Color())};
    }

    void RefreshFramePreview()
    {
        auto const state = CurrentFrame();
        auto const color = borderPicker.Color();
        borderSwatch.IsEnabled(state.border == mica::BorderMode::Custom);
        PaintSwatch(borderSwatch, color);
        if (state.border == mica::BorderMode::Custom) {
            framePreview.BorderBrush(Media::SolidColorBrush(color));
        } else {
            framePreview.BorderBrush(Brush(L"#AF9AB0", state.border == mica::BorderMode::Hidden ? 0 : 125));
        }
        double const radius = state.corners == mica::CornerMode::Square ? 0 :
                              state.corners == mica::CornerMode::Small ? 4 : 9;
        framePreview.CornerRadius({radius, radius, radius, radius});
    }

    void ChangeFramePreview()
    {
        RefreshFramePreview();
        QueueLive();
    }

    void SetFrameEditor(mica::FrameStyle const& frame)
    {
        borderMode.SelectedIndex(static_cast<int>(frame.border));
        cornerMode.SelectedIndex(static_cast<int>(frame.corners));
        borderPicker.Color(Color(mica::FormatRgb(frame.borderRgb)));
        RefreshFramePreview();
    }

    fire_and_forget ImportWallpaper(std::filesystem::path path, std::filesystem::path directory)
    {
        auto lifetime = shared_from_this();
        apartment_context ui;
        auto const revision = wallpaperRevision;
        chooseWallpaper.IsEnabled(false);
        wallpaperHint.Text(Tr(L"Loading background…"));
        // Validate every frame off the UI thread. Keep the current picture
        // on screen and let the user adjust it while the new file loads.
        std::optional<mica::BackgroundStyle> imported;
        hstring failure;
        co_await resume_background();
        auto const apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        try {
            if (apartment != RPC_E_CHANGED_MODE) check_hresult(apartment);
            imported = mica::StoreBackground(directory, mica::ReadBackgroundBytes(path));
        } catch (hresult_error const& error) { failure = error.message(); }
        catch (std::exception const& error) { failure = to_hstring(error.what()); }
        if (SUCCEEDED(apartment)) CoUninitialize();
        co_await ui;
        if (!closed) chooseWallpaper.IsEnabled(true);
        if (closed || revision != wallpaperRevision) {
            // A theme switch or removal superseded this selection.
            if (imported) {
                std::error_code ignored;
                std::filesystem::remove(mica::BackgroundAssetPath(directory, *imported), ignored);
            }
            co_return;
        }
        if (!imported) {
            RefreshWallpaperHint();
            SetStatus(failure, InfoBarSeverity::Error);
            co_return;
        }
        Run([&] {
            auto next = wallpaper;
            next.asset = imported->asset;
            SetWallpaper(next);
            QueueLive();
        });
    }

    void RefreshWallpaperHint()
    {
        if (!mica::HasBackground(wallpaper)) {
            wallpaperHint.Text(Tr(L"Choose a JPG, PNG, GIF or BMP up to 16 MB. The image fills the Discord window."));
        } else if (materials.SelectedIndex() == 3 || hdr.SelectedIndex() == 1) {
            wallpaperHint.Text(Tr(L"Solid mode hides the background. Choose a translucent backdrop and HDR setting. Theme exports include the image."));
        } else {
            wallpaperHint.Text(Tr(L"Zoom in to adjust the crop. Blur is shown live in Discord. Theme exports include the original file."));
        }
    }

    // Load the private asset by content, independent of its extension. Each
    // selection has a separate bitmap so an old decode cannot replace a new one.
    static fire_and_forget LoadWallpaperPreview(std::filesystem::path path, Image image, TextBlock placeholder, bool playAnimation)
    {
        Media::Imaging::BitmapImage bitmap;
        bitmap.DecodePixelWidth(480);
        bitmap.AutoPlay(playAnimation);
        image.Source(bitmap);
        try {
            using namespace Windows::Storage;
            auto stream = co_await Streams::FileRandomAccessStream::OpenAsync(
                path.native(), FileAccessMode::Read, StorageOpenOptions::AllowOnlyReaders,
                Streams::FileOpenDisposition::OpenExisting);
            co_await bitmap.SetSourceAsync(stream);
        } catch (hresult_error const&) {
            if (image.Source() == bitmap) placeholder.Text(Tr(L"Preview unavailable"));
        }
    }

    void PositionWallpaperPreview()
    {
        wallpaperPreview.Opacity(wallpaper.opacity / 100.0);
        auto const source = wallpaperPreview.Source();
        if (!source) return;
        auto const bitmap = source.as<Media::Imaging::BitmapImage>();
        double const w = wallpaperViewport.ActualWidth(), h = wallpaperViewport.ActualHeight();
        if (!bitmap.PixelWidth() || !bitmap.PixelHeight() || !w || !h) return;
        // Cover the viewport, then align only the overflow along each axis.
        auto const scale = std::max(w / bitmap.PixelWidth(), h / bitmap.PixelHeight()) * wallpaper.zoom / 100.0;
        auto const width = bitmap.PixelWidth() * scale, height = bitmap.PixelHeight() * scale;
        wallpaperPreview.Width(width);
        wallpaperPreview.Height(height);
        Canvas::SetLeft(wallpaperPreview, (w - width) * wallpaper.positionX / 100.0);
        Canvas::SetTop(wallpaperPreview, (h - height) * wallpaper.positionY / 100.0);
    }

    void SyncWallpaperSliders()
    {
        bool const selected = mica::HasBackground(wallpaper);
        for (auto const& [slider, field] : wallpaperSliders) {
            slider.IsEnabled(selected);
            slider.Value(wallpaper.*field);
        }
        resetWallpaper.IsEnabled(selected);
        removeWallpaper.IsEnabled(selected);
        PositionWallpaperPreview();
    }

    void SetWallpaper(mica::BackgroundStyle const& style)
    {
        ++wallpaperRevision;
        wallpaper = style;
        bool const selected = mica::HasBackground(wallpaper);
        wallpaperPlaceholder.Text(selected ? L"" : Tr(L"No background image"));
        if (selected) {
            LoadWallpaperPreview(mica::BackgroundAssetPath(mica::AppData() / L"backgrounds", wallpaper),
                                 wallpaperPreview, wallpaperPlaceholder, animate);
        } else {
            wallpaperPreview.Source(nullptr);
        }
        SyncWallpaperSliders();
        RefreshWallpaperHint();
    }

    void RefreshHomeIconHint()
    {
        if (homeIcon.mode == mica::HomeIconMode::Flame) {
            homeIconHint.Text(Format(L"Flame color  {}", mica::FormatRgb(homeIcon.rgb)));
        } else if (homeIcon.mode == mica::HomeIconMode::Image && homeIcon.asset.front()) {
            homeIconHint.Text(Tr(L"This image is included when you export the theme."));
        } else {
            homeIconHint.Text(Tr(L"Customize the Home button at the top of the server list. Supports JPG, PNG, GIF and BMP."));
        }
    }

    void SetHomeIcon(mica::HomeIconStyle const& icon)
    {
        homeIcon = icon;
        homeIconMode.SelectedIndex(static_cast<int>(icon.mode));
        RefreshHomeIconHint();
    }

    void SetEditor(mica::Profile const& profile)
    {
        for (size_t i = 0; i < Materials.size(); ++i) {
            if (profile.material == Materials[i]) materials.SelectedIndex(static_cast<int>(i));
        }
        for (size_t i = 0; i < HdrOptions.size(); ++i) {
            if (profile.hdr == HdrOptions[i]) hdr.SelectedIndex(static_cast<int>(i));
        }
        keepBackdrop.IsOn(profile.keepBackdropInBackground);
        protectChatText.IsOn(profile.protectChatText);
        SetFrameEditor(profile.frame);
        SetHomeIcon(profile.homeIcon);
        SetWallpaper(profile.background);
        editorPalette = profile.palette;
        surfaceBlur = profile.surfaceBlur;
        LoadPalette();
    }

    mica::Profile CurrentProfile() const
    {
        mica::Profile profile;
        profile.material = Materials.at(materials.SelectedIndex());
        profile.hdr = HdrOptions.at(hdr.SelectedIndex());
        profile.keepBackdropInBackground = keepBackdrop.IsOn();
        profile.protectChatText = protectChatText.IsOn();
        profile.frame = CurrentFrame();
        profile.homeIcon = homeIcon;
        profile.background = wallpaper;
        if (profile.homeIcon.mode == mica::HomeIconMode::Image && !profile.homeIcon.asset.front()) {
            profile.homeIcon.mode = mica::HomeIconMode::Discord;
        }
        profile.palette = editorPalette;
        profile.surfaceBlur = surfaceBlur;
        return profile;
    }

    void SendPreview(mica::Profile profile)
    {
        if (closed) return;
        // Consent belongs to the live session, never to saved or exported themes.
        profile.captureForProfileBlur = profileCapture.IsOn() && profile.surfaceBlur[mica::ProfileCard] > 0;
        mica::SendLiveProfile(profile);
    }

    void QueueLive()
    {
        if (!liveTimer || materials.SelectedIndex() < 0 || hdr.SelectedIndex() < 0) return;
        if (!liveTimer.IsRunning()) liveTimer.Start();
    }

    void Save()
    {
        auto const profile = CurrentProfile();
        auto const named = themeSelection >= 0 && themes.at(themeSelection).profile == profile;
        mica::SaveProfile(ProfilePath(), profile, named ? themes.at(themeSelection).name : std::wstring_view{});
        if (!named && themeSelection >= 0) {
            themeSelection = -1;
            RefreshThemePicker();
            RefreshPalette();
        }
        SendPreview(profile);
    }

    void SetStatus(hstring const& message, InfoBarSeverity severity)
    {
        status.Message(LocalizedMessage(message));
        status.Severity(severity);
        status.IsOpen(true);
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
        updateText.Text(Tr(L"Checking GitHub Releases…"));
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
            updateText.Text(Format(L"Version {} is available.", update->tag));
            if (!interactive) SetStatus(Tr(L"An update is available in Settings."), InfoBarSeverity::Informational);
        } else if (!failure.empty()) {
            updateText.Text(Format(L"Update check failed. {}", std::wstring_view(LocalizedMessage(failure))));
        } else {
            updateText.Text(Tr(L"You’re up to date."));
        }
    }

    fire_and_forget InstallUpdate()
    {
        auto lifetime = shared_from_this();
        if (!update) co_return;
        if (mica::SessionActive()) {
            updateText.Text(Tr(L"Quit the Mica-managed Discord session before installing an update."));
            co_return;
        }
        apartment_context ui;
        auto const release = *update;
        SetUpdateBusy(true);
        installingUpdate = true;
        language.IsEnabled(false);
        updateText.Text(Tr(L"Downloading and verifying the installer…"));
        std::filesystem::path installer;
        hstring failure;
        co_await resume_background();
        try { installer = mica::DownloadUpdate(release); }
        catch (hresult_error const& error) { failure = error.message(); }
        catch (std::exception const& error) { failure = to_hstring(error.what()); }
        co_await ui;
        if (closed) co_return;
        SetUpdateBusy(false);
        installingUpdate = false;
        language.IsEnabled(!configuring);
        if (!failure.empty()) {
            updateText.Text(LocalizedMessage(failure));
            co_return;
        }
        if (mica::SessionActive()) {
            updateText.Text(Tr(L"Quit Discord before running the verified installer."));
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

    void SwitchLanguage(Preference preference)
    {
        auto const previous = settings;
        if (mica::locale::IsFrench(preference) == mica::locale::French()) {
            mica::locale::Save(preference);
            previous->preference = preference;
            return;
        }

        auto const oldWindow = previous->window.AppWindow();
        auto const position = oldWindow.Position();
        auto const size = oldWindow.Size();
        using namespace Microsoft::UI::Windowing;
        auto const presenter = oldWindow.Presenter().try_as<OverlappedPresenter>();
        auto const maximized = presenter && presenter.State() == OverlappedPresenterState::Maximized;
        EditorState editor{previous->CurrentProfile(), previous->themes, previous->themeSelection};
        std::shared_ptr<SettingsWindow> replacement;
        mica::locale::Use(preference);
        try {
            replacement = std::make_shared<SettingsWindow>(preference, [this](Preference choice) { SwitchLanguage(choice); },
                                                            std::move(editor));
            auto const newWindow = replacement->window.AppWindow();
            if (maximized) {
                newWindow.Presenter().as<OverlappedPresenter>().Maximize();
            } else {
                newWindow.MoveAndResize({position.X, position.Y, size.Width, size.Height});
            }
            mica::locale::Save(preference);
        } catch (...) {
            if (replacement) replacement->window.Close();
            mica::locale::Use(previous->preference);
            throw;
        }
        settings = std::move(replacement);
        settings->window.Activate();
        previous->window.Close();
        settings->SendPreview(settings->CurrentProfile());
        settings->CheckUpdates(false);
    }

    void OnLaunched(LaunchActivatedEventArgs const&)
    {
        try {
            Resources().MergedDictionaries().Append(XamlControlsResources());
            auto const preference = mica::locale::Load();
            mica::locale::Use(preference);
            settings = std::make_shared<SettingsWindow>(preference, [this](Preference choice) { SwitchLanguage(choice); });
            settings->window.Activate();
            settings->CheckUpdates(false);
        } catch (hresult_error const& error) {
            MessageBoxW(nullptr, LocalizedMessage(error.message()).c_str(), Title, MB_OK | MB_ICONERROR);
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
        if (std::wstring_view(command) == L"--watch-discord") return mica::WatchDiscord();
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
