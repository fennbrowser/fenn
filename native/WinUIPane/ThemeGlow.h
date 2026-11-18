#pragma once
#include <winrt/Microsoft.UI.Composition.SystemBackdrops.h>
#include <winrt/Microsoft.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <string>
#include <vector>

// SPIKE (2026-11-18), colour theme design record: colour-theme glows seen
// through the frosted window, and Home's rising glow. Enabled only by
// FENN_THEME_COLORS; colours come from the environment, not Firefox, and the
// harmony maths belongs in ShellCore before this ships.
namespace NativeThemeGlow {
using Color = winrt::Windows::UI::Color;

// OKLab (Björn Ottosson), so hue rotations keep lightness and chroma.
struct Lab {
    double L, a, b;
};
inline double ToLinear(double c) {
    return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}
inline double ToGamma(double c) {
    return c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1 / 2.4) - 0.055;
}
inline Lab ToOklab(Color c) {
    const double r = ToLinear(c.R / 255.0), g = ToLinear(c.G / 255.0), b = ToLinear(c.B / 255.0);
    const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    return {0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
            1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
            0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s};
}
// False when the colour is outside sRGB.
inline bool FromOklab(Lab lab, Color& out) {
    const double l = std::pow(lab.L + 0.3963377774 * lab.a + 0.2158037573 * lab.b, 3);
    const double m = std::pow(lab.L - 0.1055613458 * lab.a - 0.0638541728 * lab.b, 3);
    const double s = std::pow(lab.L - 0.0894841775 * lab.a - 1.2914855480 * lab.b, 3);
    const double rgb[]{4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
                       -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
                       -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s};
    uint8_t channel[3]{};
    bool inside = true;
    for (int i = 0; i < 3; ++i) {
        if (rgb[i] < -1e-4 || rgb[i] > 1 + 1e-4) inside = false;
        channel[i] = static_cast<uint8_t>(std::lround(std::clamp(ToGamma(std::clamp(rgb[i], 0.0, 1.0)), 0.0, 1.0) * 255));
    }
    out = {255, channel[0], channel[1], channel[2]};
    return inside;
}
// The same lightness and chroma at another hue, chroma reduced into sRGB.
inline Color Rotate(Color base, double degrees) {
    const Lab lab = ToOklab(base);
    const double chroma = std::hypot(lab.a, lab.b);
    const double hue = std::atan2(lab.b, lab.a) + degrees * 3.14159265358979323846 / 180;
    double low = 0, high = chroma;
    Color out{};
    for (int i = 0; i < 24; ++i) {
        const double c = (low + high) / 2;
        if (FromOklab({lab.L, c * std::cos(hue), c * std::sin(hue)}, out))
            low = c;
        else
            high = c;
    }
    FromOklab({lab.L, low * std::cos(hue), low * std::sin(hue)}, out);
    return out;
}
inline Color Mix(Color a, Color b, double t) {
    const Lab x = ToOklab(a), y = ToOklab(b);
    Color out{};
    FromOklab({x.L + (y.L - x.L) * t, x.a + (y.a - x.a) * t, x.b + (y.b - x.b) * t}, out);
    return out;
}

inline std::wstring Environment(const wchar_t* name) {
    wchar_t value[256]{};
    const DWORD length = GetEnvironmentVariableW(name, value, 256);
    return length && length < 256 ? std::wstring(value, length) : std::wstring();
}
inline double EnvironmentNumber(const wchar_t* name, double fallback) {
    const auto text = Environment(name);
    if (text.empty()) return fallback;
    wchar_t* end{};
    const double value = std::wcstod(text.c_str(), &end);
    return end && !*end && value >= 0 && value <= 1 ? value : fallback;
}

struct Settings {
    std::vector<Color> colors;
    float frost = 0.35f, tint = 0.35f, glow = 1.0f;
    bool Enabled() const { return !colors.empty(); }
};
// FENN_THEME_COLORS="#rrggbb[,#rrggbb[,#rrggbb]]", optionally
// FENN_THEME_HARMONY=complementary|analogous|triadic|split with one colour.
inline Settings const& Current() {
    static const Settings settings = [] {
        Settings result;
        const auto text = Environment(L"FENN_THEME_COLORS");
        size_t at = 0;
        while (at < text.size() && result.colors.size() < 3) {
            const size_t end = (std::min)(text.find(L',', at), text.size());
            auto item = text.substr(at, end - at);
            if (!item.empty() && item[0] == L'#') item.erase(0, 1);
            if (item.size() == 6 && item.find_first_not_of(L"0123456789abcdefABCDEF") == std::wstring::npos) {
                const auto value = std::wcstoul(item.c_str(), nullptr, 16);
                result.colors.push_back(
                    {255, uint8_t(value >> 16), uint8_t(value >> 8), uint8_t(value)});
            }
            at = end + 1;
        }
        const auto harmony = Environment(L"FENN_THEME_HARMONY");
        if (result.colors.size() == 1) {
            const Color base = result.colors[0];
            std::vector<double> turns;
            if (harmony == L"complementary") turns = {180};
            else if (harmony == L"analogous") turns = {-30, 30};
            else if (harmony == L"triadic") turns = {120, 240};
            else if (harmony == L"split") turns = {150, 210};
            for (double turn : turns) result.colors.push_back(Rotate(base, turn));
        }
        result.frost = float(EnvironmentNumber(L"FENN_THEME_FROST", result.frost));
        result.tint = float(EnvironmentNumber(L"FENN_THEME_TINT", result.tint));
        result.glow = float(EnvironmentNumber(L"FENN_THEME_GLOW", result.glow));
        return result;
    }();
    return settings;
}
inline bool HighContrast() {
    return winrt::Windows::UI::ViewManagement::AccessibilitySettings().HighContrast();
}

// Layer 1: Mica whose tint mixes the theme's own base colour toward the
// palette's first colour. Windows keeps its activation and fallback handling.
struct TintedMica : winrt::Microsoft::UI::Xaml::Media::SystemBackdropT<TintedMica> {
    using Target = winrt::Microsoft::UI::Composition::ICompositionSupportsSystemBackdrop;
    using MicaKind = winrt::Microsoft::UI::Composition::SystemBackdrops::MicaKind;
    TintedMica(MicaKind kind) : kind(kind) {}
    void OnTargetConnected(Target const& target, winrt::Microsoft::UI::Xaml::XamlRoot const& root) {
        SystemBackdropT<TintedMica>::OnTargetConnected(target, root);
        if (controller) return;
        controller = winrt::Microsoft::UI::Composition::SystemBackdrops::MicaController();
        controller.Kind(kind);
        configuration = GetDefaultSystemBackdropConfiguration(target, root);
        Retint();
        controller.SetSystemBackdropConfiguration(configuration);
        controller.AddSystemBackdropTarget(target);
    }
    void OnTargetDisconnected(Target const& target) {
        SystemBackdropT<TintedMica>::OnTargetDisconnected(target);
        if (!controller) return;
        controller.RemoveSystemBackdropTarget(target);
        controller.Close();
        controller = nullptr;
    }
    void OnDefaultSystemBackdropConfigurationChanged(Target const& target,
                                                     winrt::Microsoft::UI::Xaml::XamlRoot const& root) {
        if (!controller) return;
        configuration = GetDefaultSystemBackdropConfiguration(target, root);
        controller.SetSystemBackdropConfiguration(configuration);
        Retint();
    }

   private:
    void Retint() {
        auto const& settings = Current();
        if (!settings.Enabled() || HighContrast()) {
            controller.ResetProperties();
            return;
        }
        const bool dark =
            configuration &&
            configuration.Theme() == winrt::Microsoft::UI::Composition::SystemBackdrops::SystemBackdropTheme::Dark;
        const Color base = dark ? Color{255, 0x20, 0x20, 0x20} : Color{255, 0xF3, 0xF3, 0xF3};
        controller.TintColor(Mix(base, settings.colors[0], settings.tint));
        controller.TintOpacity(dark ? 0.8f : 0.5f);
        controller.FallbackColor(Mix(base, settings.colors[0], settings.tint * 0.5));
    }
    MicaKind kind;
    winrt::Microsoft::UI::Composition::SystemBackdrops::MicaController controller{nullptr};
    winrt::Microsoft::UI::Composition::SystemBackdrops::SystemBackdropConfiguration configuration{nullptr};
};

// Layers 2 and 3: edgeless glows on an empty host, and the in-app acrylic frost
// as the host's next sibling (a Composition child visual draws above its host's
// own XAML children). One element at the bottom of the window's root canvas,
// not hit-testable and outside UI Automation.
struct Layer {
    using Sprite = winrt::Microsoft::UI::Composition::SpriteVisual;
    winrt::Microsoft::UI::Xaml::Controls::Canvas root{nullptr};
    winrt::Microsoft::UI::Xaml::Controls::Grid scope{nullptr};
    winrt::Microsoft::UI::Composition::Compositor compositor{nullptr};
    winrt::Microsoft::UI::Composition::ContainerVisual ambient{nullptr}, band{nullptr};
    std::vector<Sprite> ambientGlows, bandGlows;
    winrt::event_token sizeChanged{};
    bool home{};
    float width{}, height{};

    bool Attached() const { return scope != nullptr; }
    void Attach(winrt::Microsoft::UI::Xaml::Controls::Canvas const& target) {
        using namespace winrt::Microsoft::UI::Xaml;
        auto const& settings = Current();
        if (Attached() || !target || !settings.Enabled() || HighContrast()) return;
        root = target;
        wchar_t frost[16]{};
        swprintf_s(frost, L"%.3f", settings.frost);
        const std::wstring xaml =
            std::wstring(LR"(<Grid xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
              xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml"
              IsHitTestVisible="False" AutomationProperties.AccessibilityView="Raw">
          <Grid.Resources>
            <ResourceDictionary>
              <ResourceDictionary.ThemeDictionaries>
                <ResourceDictionary x:Key="Light"><AcrylicBrush x:Key="FennThemeFrost" TintColor="#F3F3F3" TintOpacity=")") +
            frost + LR"(" TintLuminosityOpacity="0.6" FallbackColor="#C0F3F3F3"/></ResourceDictionary>
                <ResourceDictionary x:Key="Default"><AcrylicBrush x:Key="FennThemeFrost" TintColor="#202020" TintOpacity=")" +
            frost + LR"(" TintLuminosityOpacity="0.7" FallbackColor="#C0202020"/></ResourceDictionary>
                <ResourceDictionary x:Key="HighContrast"><SolidColorBrush x:Key="FennThemeFrost" Color="{ThemeResource SystemColorWindowColor}"/></ResourceDictionary>
              </ResourceDictionary.ThemeDictionaries>
            </ResourceDictionary>
          </Grid.Resources>
          <Grid/>
          <Border Background="{ThemeResource FennThemeFrost}"/>
        </Grid>)";
        scope = Markup::XamlReader::Load(xaml).as<Controls::Grid>();
        auto host = scope.Children().GetAt(0).as<Controls::Grid>();
        compositor = winrt::Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(root).Compositor();
        auto container = compositor.CreateContainerVisual();
        container.RelativeSizeAdjustment({1, 1});
        ambient = compositor.CreateContainerVisual();
        band = compositor.CreateContainerVisual();
        ambient.RelativeSizeAdjustment({1, 1});
        band.RelativeSizeAdjustment({1, 1});
        band.Opacity(0);
        container.Children().InsertAtTop(ambient);
        container.Children().InsertAtTop(band);
        // Ambient: one glow per colour, anchored partly off-screen at
        // bottom-left, top-right and bottom-right.
        for (size_t i = 0; i < 3; ++i)
            ambientGlows.push_back(Glow(settings.colors[i % settings.colors.size()], ambient, 0.75f * settings.glow));
        // Home's band: three wide glows across the width.
        for (size_t i = 0; i < 3; ++i)
            bandGlows.push_back(Glow(settings.colors[(i + 1) % settings.colors.size()], band, settings.glow));
        winrt::Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(host, container);
        root.Children().InsertAt(0, scope);
        sizeChanged = root.SizeChanged([this](auto const&, auto const&) { Layout(); });
        Layout();
    }
    void Detach() {
        if (!Attached()) return;
        root.SizeChanged(sizeChanged);
        uint32_t index{};
        if (root.Children().IndexOf(scope, index)) root.Children().RemoveAt(index);
        winrt::Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(
            scope.Children().GetAt(0), nullptr);
        ambientGlows.clear();
        bandGlows.clear();
        ambient = band = nullptr;
        compositor = nullptr;
        scope = nullptr;
        root = nullptr;
        home = false;
    }
    // Home appeared or went away. The band rises once per appearance and then
    // rests; nothing loops.
    void Home(bool shown) {
        if (!Attached() || shown == home) return;
        home = shown;
        band.StopAnimation(L"Opacity");
        for (auto& glow : bandGlows) glow.StopAnimation(L"Offset");
        if (!shown) {
            auto fade = compositor.CreateScalarKeyFrameAnimation();
            fade.InsertKeyFrame(1, 0);
            fade.Duration(std::chrono::milliseconds(250));
            band.StartAnimation(L"Opacity", fade);
            return;
        }
        if (!winrt::Windows::UI::ViewManagement::UISettings().AnimationsEnabled()) {
            band.Opacity(0.8f);
            PlaceBand(false);
            return;
        }
        // Light passing upward behind the glass: from below the window, up
        // past its resting place, then settling low in the page.
        PlaceBand(true);
        const auto rise = compositor.CreateCubicBezierEasingFunction({0.16f, 1}, {0.3f, 1});
        const auto settle = compositor.CreateCubicBezierEasingFunction({0.45f, 0}, {0.55f, 1});
        for (size_t i = 0; i < bandGlows.size(); ++i) {
            auto& glow = bandGlows[i];
            const auto size = glow.Size();
            const float x = BandX(i) - size.x / 2;
            auto motion = compositor.CreateVector3KeyFrameAnimation();
            motion.InsertKeyFrame(0, {x, height * 1.15f, 0});
            motion.InsertKeyFrame(0.5f, {x, height * 0.42f - size.y / 2, 0}, rise);
            motion.InsertKeyFrame(1, {x, height * 0.98f - size.y / 2, 0}, settle);
            motion.Duration(std::chrono::milliseconds(2400));
            motion.DelayTime(std::chrono::milliseconds(110 * i));
            motion.DelayBehavior(winrt::Microsoft::UI::Composition::AnimationDelayBehavior::SetInitialValueBeforeDelay);
            glow.StartAnimation(L"Offset", motion);
        }
        auto light = compositor.CreateScalarKeyFrameAnimation();
        light.InsertKeyFrame(0, 0);
        light.InsertKeyFrame(0.3f, 1);
        light.InsertKeyFrame(1, 0.8f);
        light.Duration(std::chrono::milliseconds(2600));
        band.StartAnimation(L"Opacity", light);
    }

   private:
    Sprite Glow(Color color, winrt::Microsoft::UI::Composition::ContainerVisual const& parent, float strength) {
        auto brush = compositor.CreateRadialGradientBrush();
        auto stop = [&](float offset, float alpha) {
            Color c = color;
            c.A = uint8_t(std::lround(255 * alpha * strength));
            brush.ColorStops().Append(compositor.CreateColorGradientStop(offset, c));
        };
        // A long, gentle falloff: no visible edge.
        stop(0, 1);
        stop(0.35f, 0.6f);
        stop(0.65f, 0.22f);
        stop(1, 0);
        auto sprite = compositor.CreateSpriteVisual();
        sprite.Brush(brush);
        parent.Children().InsertAtTop(sprite);
        return sprite;
    }
    float BandX(size_t i) const { return width * (0.18f + 0.32f * float(i)); }
    void PlaceBand(bool below) {
        for (size_t i = 0; i < bandGlows.size(); ++i) {
            auto& glow = bandGlows[i];
            const float w = width * 0.8f, h = height * 0.7f;
            glow.Size({w, h});
            glow.Offset({BandX(i) - w / 2, below ? height * 1.15f : height * 0.98f - h / 2, 0});
        }
    }
    void Layout() {
        if (!Attached()) return;
        width = float(root.ActualWidth());
        height = float(root.ActualHeight());
        scope.Width(width);
        scope.Height(height);
        const float reach = (std::max)(width, height);
        const struct {
            float x, y, radius;
        } anchors[]{{0.1f, 1.0f, 0.62f}, {0.95f, 0.0f, 0.5f}, {0.9f, 0.95f, 0.45f}};
        for (size_t i = 0; i < ambientGlows.size(); ++i) {
            const float r = reach * anchors[i].radius;
            ambientGlows[i].Size({2 * r, 2 * r});
            ambientGlows[i].Offset({width * anchors[i].x - r, height * anchors[i].y - r, 0});
        }
        if (home) {
            for (auto& glow : bandGlows) glow.StopAnimation(L"Offset");
            PlaceBand(false);
        } else
            PlaceBand(true);
    }
};
}  // namespace NativeThemeGlow
