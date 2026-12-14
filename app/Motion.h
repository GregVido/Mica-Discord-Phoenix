#pragma once

#include <winrt/Microsoft.UI.Composition.h>
#include <winrt/Microsoft.UI.Xaml.Hosting.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <chrono>
#include <cmath>
#include <random>

namespace mica::motion {

namespace composition = winrt::Microsoft::UI::Composition;
namespace hosting = winrt::Microsoft::UI::Xaml::Hosting;
using namespace std::chrono_literals;

inline composition::ShapeVisual Dot(composition::Compositor const& compositor, float radius, winrt::Windows::UI::Color color)
{
    auto visual = compositor.CreateShapeVisual();
    visual.Size({radius * 2, radius * 2});
    auto shape = compositor.CreateEllipseGeometry();
    shape.Center({radius, radius});
    shape.Radius({radius, radius});
    auto sprite = compositor.CreateSpriteShape(shape);
    sprite.FillBrush(compositor.CreateColorBrush(color));
    visual.Shapes().Append(sprite);
    return visual;
}

inline void Embers(winrt::Microsoft::UI::Xaml::UIElement const& anchor, bool animate)
{
    if (!animate) return;
    auto compositor = hosting::ElementCompositionPreview::GetElementVisual(anchor).Compositor();
    auto layer = compositor.CreateContainerVisual();
    layer.RelativeSizeAdjustment({1, 1});
    hosting::ElementCompositionPreview::SetElementChildVisual(anchor, layer);
    std::mt19937 random(4807);
    std::uniform_real_distribution<float> next(0, 1);
    for (int i = 0; i < 38; ++i) {
        float const x = next(random);
        float const drift = (next(random) - 0.5f) * .16f;
        auto ember = Dot(compositor, 0.65f + 1.65f * next(random), i % 4 ? winrt::Windows::UI::Color{255, 255, 113, 62}
                                                                         : winrt::Windows::UI::Color{255, 255, 194, 110});
        layer.Children().InsertAtTop(ember);
        auto travel = compositor.CreateVector3KeyFrameAnimation();
        travel.InsertKeyFrame(0, {x, 1.06f, 0});
        travel.InsertKeyFrame(.55f, {x + drift, .49f, 0});
        travel.InsertKeyFrame(1, {x + drift / 2, -.06f, 0});
        auto const duration = std::chrono::milliseconds(7500 + static_cast<int>(next(random) * 9500));
        auto const delay = std::chrono::milliseconds(static_cast<int>(next(random) * 9000));
        travel.Duration(duration);
        travel.DelayTime(delay);
        travel.IterationBehavior(composition::AnimationIterationBehavior::Forever);
        ember.StartAnimation(L"RelativeOffsetAdjustment", travel);
        auto fade = compositor.CreateScalarKeyFrameAnimation();
        fade.InsertKeyFrame(0, 0);
        fade.InsertKeyFrame(.26f, .22f + .5f * next(random));
        fade.InsertKeyFrame(.62f, .10f + .27f * next(random));
        fade.InsertKeyFrame(1, 0);
        fade.Duration(duration);
        fade.DelayTime(delay);
        fade.IterationBehavior(composition::AnimationIterationBehavior::Forever);
        ember.Opacity(0);
        ember.StartAnimation(L"Opacity", fade);
    }
}

inline void Celebrate(winrt::Microsoft::UI::Xaml::UIElement const& stage,
                      winrt::Microsoft::UI::Xaml::UIElement const& flame, bool animate)
{
    if (!animate) return;
    auto logo = hosting::ElementCompositionPreview::GetElementVisual(flame);
    auto compositor = logo.Compositor();
    hosting::ElementCompositionPreview::SetIsTranslationEnabled(flame, true);
    logo.CenterPoint({38, 38, 0});
    auto easing = compositor.CreateCubicBezierEasingFunction({.16f, .73f}, {.2f, 1});
    auto lift = compositor.CreateVector3KeyFrameAnimation();
    lift.InsertKeyFrame(0, {0, 32, 0});
    lift.InsertKeyFrame(.66f, {0, -7, 0}, easing);
    lift.InsertKeyFrame(1, {0, 0, 0}, easing);
    lift.Duration(980ms);
    logo.Properties().StartAnimation(L"Translation", lift);
    auto scale = compositor.CreateVector3KeyFrameAnimation();
    scale.InsertKeyFrame(0, {.36f, .36f, 1});
    scale.InsertKeyFrame(.62f, {1.19f, 1.19f, 1}, easing);
    scale.InsertKeyFrame(1, {1, 1, 1}, easing);
    scale.Duration(980ms);
    logo.StartAnimation(L"Scale", scale);

    auto layer = compositor.CreateContainerVisual();
    layer.RelativeSizeAdjustment({1, 1});
    hosting::ElementCompositionPreview::SetElementChildVisual(stage, layer);
    for (int i = 0; i < 30; ++i) {
        float const angle = static_cast<float>(i) * 2.399963f;
        float const distance = 35.0f + static_cast<float>((i * 43) % 70);
        auto spark = Dot(compositor, 1.2f + static_cast<float>(i % 3), {255, 255, static_cast<uint8_t>(118 + i % 4 * 27), 66});
        spark.RelativeOffsetAdjustment({.5f, .54f, 0});
        layer.Children().InsertAtTop(spark);
        auto travel = compositor.CreateVector3KeyFrameAnimation();
        travel.InsertKeyFrame(0, {0, 12, 0});
        travel.InsertKeyFrame(1, {std::cos(angle) * distance, std::sin(angle) * distance - 32, 0}, easing);
        travel.Duration(1000ms + i % 5 * 60ms);
        spark.StartAnimation(L"Offset", travel);
        auto fade = compositor.CreateScalarKeyFrameAnimation();
        fade.InsertKeyFrame(0, 0);
        fade.InsertKeyFrame(.17f, 1);
        fade.InsertKeyFrame(1, 0);
        fade.Duration(travel.Duration());
        spark.StartAnimation(L"Opacity", fade);
    }
}

}
