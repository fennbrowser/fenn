#pragma once
#include <winrt/Microsoft.UI.Composition.SystemBackdrops.h>
#include <winrt/Microsoft.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <random>
#include <string>
#include <vector>

// SPIKE (2026-11-18), colour theme design record: colour-theme glows seen
// through the frosted window, and Home's rising glow. Enabled only by
// FENN_THEME_COLORS; colours come from the environment, not Firefox, and the
// harmony maths belongs in ShellCore before this ships.
namespace NativeThemeGlow {
using Color = winrt::Windows::UI::Color;
inline constexpr double kPi = 3.14159265358979323846;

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
        channel[i] =
            static_cast<uint8_t>(std::lround(std::clamp(ToGamma(std::clamp(rgb[i], 0.0, 1.0)), 0.0, 1.0) * 255));
    }
    out = {255, channel[0], channel[1], channel[2]};
    return inside;
}
// The largest chroma sRGB holds at this lightness and hue.
inline double MaxChroma(double lightness, double hue, double limit) {
    double low = 0, high = limit;
    Color out{};
    for (int i = 0; i < 20; ++i) {
        const double c = (low + high) / 2;
        if (FromOklab({lightness, c * std::cos(hue), c * std::sin(hue)}, out))
            low = c;
        else
            high = c;
    }
    return low;
}
// Another hue as vivid as the base. Keeping the base's lightness turns some
// hues muddy (a blue's complement at a blue's lightness is olive), because
// sRGB holds each hue's strongest colour at a different lightness. Move the
// lightness only as far as needed to keep the base's chroma.
inline Color Rotate(Color base, double degrees) {
    const Lab lab = ToOklab(base);
    const double chroma = std::hypot(lab.a, lab.b);
    const double hue = std::atan2(lab.b, lab.a) + degrees * kPi / 180;
    double best = lab.L, bestChroma = -1;
    for (int step = 0; step <= 60; ++step) {
        const double offset = (step % 2 ? 1 : -1) * 0.005 * ((step + 1) / 2);
        const double lightness = lab.L + offset;
        if (lightness < 0.35 || lightness > 0.92) continue;
        const double fit = MaxChroma(lightness, hue, chroma);
        if (fit >= chroma * 0.98) {
            best = lightness;
            bestChroma = fit;
            break;
        }
        if (fit > bestChroma) {
            best = lightness;
            bestChroma = fit;
        }
    }
    Color out{};
    FromOklab({best, bestChroma * std::cos(hue), bestChroma * std::sin(hue)}, out);
    return out;
}
inline Color Mix(Color a, Color b, double t) {
    const Lab x = ToOklab(a), y = ToOklab(b);
    Color out{};
    FromOklab({x.L + (y.L - x.L) * t, x.a + (y.a - x.a) * t, x.b + (y.b - x.b) * t}, out);
    return out;
}
// The colour as light for the theme. Glow colours are composited over the
// window's own light or dark base, so a dark pick on a light window reads as a
// grey veil, not coloured light (navy, brown and black did), and a pale pick
// on a dark window as fog. Keep the hue, move lightness into a band that suits
// the theme, and keep as much chroma as sRGB holds there. Complements then
// meet at a pale highlight (light) or a soft dark (dark) instead of mid grey.
inline Color Lift(Color color, bool dark) {
    const Lab lab = ToOklab(color);
    const double chroma = std::hypot(lab.a, lab.b);
    const double picked = std::atan2(lab.b, lab.a);
    // Yellow only stays yellow when light. Under the dark frost the window
    // sits near 20 % brightness, where yellow can only read as brown, and the
    // greenish side of it as olive. Hues near yellow (about 95 degrees in
    // OKLCH, fading out by 40 degrees either side, before orange and lime) get
    // a higher dark band and turn toward amber (62 degrees), which darkens
    // into a warm bronze instead.
    const double fromYellow = std::abs(std::remainder(picked - 95 * kPi / 180, 2 * kPi)), reach = 40 * kPi / 180;
    const double yellow = fromYellow < reach ? 0.5 * (1 + std::cos(kPi * fromYellow / reach)) : 0.0;
    const double hue = dark ? picked - 0.8 * yellow * std::remainder(picked - 62 * kPi / 180, 2 * kPi) : picked;
    const double lightness =
        dark ? std::clamp(lab.L, 0.5 + 0.1 * yellow, 0.68 + 0.14 * yellow) : std::clamp(lab.L, 0.72, 0.9);
    const double fit = MaxChroma(lightness, hue, chroma);
    Color out{};
    FromOklab({lightness, fit * std::cos(hue), fit * std::sin(hue)}, out);
    return out;
}
inline bool Neutral(Color color) {
    const Lab lab = ToOklab(color);
    return std::hypot(lab.a, lab.b) < 0.03;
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
    // Cost attribution only: FENN_THEME_SPIKE_OFF lists parts to leave out
    // (frost, drift, band, colour, edge, mica, sheet, layer), comma-separated.
    std::wstring off;
    bool Enabled() const { return !colors.empty(); }
    bool Off(wchar_t const* part) const { return off.find(part) != std::wstring::npos; }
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
                result.colors.push_back({255, uint8_t(value >> 16), uint8_t(value >> 8), uint8_t(value)});
            }
            at = end + 1;
        }
        const auto harmony = Environment(L"FENN_THEME_HARMONY");
        if (result.colors.size() == 1) {
            const Color base = result.colors[0];
            std::vector<double> turns;
            if (harmony == L"complementary")
                turns = {180};
            else if (harmony == L"analogous")
                turns = {-30, 30};
            else if (harmony == L"triadic")
                turns = {120, 240};
            else if (harmony == L"split")
                turns = {150, 210};
            for (double turn : turns) result.colors.push_back(Rotate(base, turn));
        }
        result.frost = float(EnvironmentNumber(L"FENN_THEME_FROST", result.frost));
        result.tint = float(EnvironmentNumber(L"FENN_THEME_TINT", result.tint));
        result.glow = float(EnvironmentNumber(L"FENN_THEME_GLOW", result.glow));
        result.off = Environment(L"FENN_THEME_SPIKE_OFF");
        return result;
    }();
    return settings;
}
inline bool HighContrast() {
    return winrt::Windows::UI::ViewManagement::AccessibilitySettings().HighContrast();
}
// The selected tab and the navigation row share one lighter "sheet" over the
// coloured frame (the stock LayerOnMicaBaseAlt fill hides most of the colour).
inline Color Sheet(bool dark) {
    return dark ? Color{0x4D, 0x2C, 0x2C, 0x2C} : Color{0x52, 0xFF, 0xFF, 0xFF};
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
        const Color primary = Lift(settings.colors[0], dark);
        controller.TintColor(Mix(base, primary, settings.tint));
        controller.TintOpacity(dark ? 0.8f : 0.5f);
        controller.FallbackColor(Mix(base, primary, settings.tint * 0.5));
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
    std::vector<Sprite> bandGlows;
    // Unequal light pools and the corner-lit edge, as in the tab group glow.
    std::vector<winrt::Microsoft::UI::Composition::CompositionRadialGradientBrush> pools, edges;
    struct PoolSpot {
        float x, y, t, peak;
    };
    std::vector<PoolSpot> poolSpots;
    winrt::Microsoft::UI::Composition::ShapeVisual edge{nullptr};
    // The edge is vector shapes above the frost, which the compositor would
    // otherwise redraw on every frame that anything beneath it moves; it is
    // shown through a cached picture as well.
    winrt::Microsoft::UI::Composition::CompositionVisualSurface edgeSurface{nullptr};
    winrt::Microsoft::UI::Composition::SpriteVisual edgePicture{nullptr};
    winrt::Microsoft::UI::Composition::CompositionRoundedRectangleGeometry outline{nullptr};
    // The wash's colours along the top-left to bottom-right diagonal (0 to 1),
    // lifted for the current theme, each at its position on the diagonal.
    struct RampStop {
        float at;
        Color color;
    };
    std::vector<RampStop> ramp;
    // Every colour stop, by where on the ramp it takes its colour, its alpha
    // and how far it is lifted toward white; recoloured when the theme changes.
    struct Tinted {
        winrt::Microsoft::UI::Composition::CompositionColorGradientStop stop;
        float t, alpha, whiten;
    };
    std::vector<Tinted> tinted;
    bool dark{};
    winrt::event_token sizeChanged{}, themeChanged{};
    bool home{};
    // The still colours (wash and pools) are drawn once into a cached
    // picture: the ambient tree is only the picture's source, not part of the
    // visible tree, so while the band or the drift animates the compositor
    // redraws one textured sprite rather than every full-window gradient.
    // The picture overhangs the window by a margin so that turning it never
    // shows its edge.
    winrt::Microsoft::UI::Composition::CompositionLinearGradientBrush washBrush{nullptr};
    winrt::Microsoft::UI::Composition::SpriteVisual wash{nullptr}, picture{nullptr};
    winrt::Microsoft::UI::Composition::CompositionVisualSurface pictureSurface{nullptr};
    std::vector<winrt::Microsoft::UI::Composition::SpriteVisual> poolSprites;
    float marginX{}, marginY{};
    // Each time Home opens, the colour pattern drifts to a slightly different
    // arrangement: the picture turns a few degrees about the window's centre
    // and slides a little (moving only the cached picture, not its gradients).
    static constexpr float maxTilt = 0.2f, maxSlide = 0.05f;
    float tilt{};
    winrt::Windows::Foundation::Numerics::float2 slide{};
    std::mt19937 random{std::random_device{}()};
    float width{}, height{};

    bool Attached() const { return scope != nullptr; }
    void Attach(winrt::Microsoft::UI::Xaml::Controls::Canvas const& target) {
        using namespace winrt::Microsoft::UI::Xaml;
        auto const& settings = Current();
        if (Attached() || !target || !settings.Enabled() || HighContrast()) return;
        root = target;
        wchar_t frost[16]{};
        swprintf_s(frost, L"%.3f", settings.frost);
        const std::wstring xaml = std::wstring(
                                      LR"(<Grid xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
              xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml"
              IsHitTestVisible="False" AutomationProperties.AccessibilityView="Raw">
          <Grid.Resources>
            <ResourceDictionary>
              <ResourceDictionary.ThemeDictionaries>
                <ResourceDictionary x:Key="Light"><AcrylicBrush x:Key="FennThemeFrost" TintColor="#F3F3F3" TintOpacity=")") +
                                  frost +
                                  LR"(" TintLuminosityOpacity="0.6" FallbackColor="#C0F3F3F3"/></ResourceDictionary>
                <ResourceDictionary x:Key="Default"><AcrylicBrush x:Key="FennThemeFrost" TintColor="#202020" TintOpacity=")" +
                                  frost +
                                  LR"(" TintLuminosityOpacity="0.7" FallbackColor="#C0202020"/></ResourceDictionary>
                <ResourceDictionary x:Key="HighContrast"><SolidColorBrush x:Key="FennThemeFrost" Color="{ThemeResource SystemColorWindowColor}"/></ResourceDictionary>
              </ResourceDictionary.ThemeDictionaries>
            </ResourceDictionary>
          </Grid.Resources>
          <Grid/>
          <Border Background="{ThemeResource FennThemeFrost}"/>
          <Grid/>
        </Grid>)";
        scope = Markup::XamlReader::Load(xaml).as<Controls::Grid>();
        if (settings.Off(L"frost")) scope.Children().GetAt(1).as<Controls::Border>().Background(nullptr);
        auto host = scope.Children().GetAt(0).as<Controls::Grid>();
        if (settings.Off(L"colour")) host.Visibility(Visibility::Collapsed);
        compositor =
            winrt::Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(root).Compositor();
        auto container = compositor.CreateContainerVisual();
        container.RelativeSizeAdjustment({1, 1});
        ambient = compositor.CreateContainerVisual();
        band = compositor.CreateContainerVisual();
        band.RelativeSizeAdjustment({1, 1});
        band.Opacity(0);
        pictureSurface = compositor.CreateVisualSurface();
        pictureSurface.SourceVisual(ambient);
        picture = compositor.CreateSpriteVisual();
        picture.Brush(compositor.CreateSurfaceBrush(pictureSurface));
        container.Children().InsertAtTop(picture);
        container.Children().InsertAtTop(band);
        // Ambient: a quiet wash across the whole window along the diagonal, so
        // no corner is left uncoloured, then light pools in the corners, so
        // the strength of the colour changes across the window instead of
        // reading as a flat fill (the tab group glow's technique).
        dark = root.ActualTheme() == ElementTheme::Dark;
        ramp = Ramp(settings.colors, dark);
        washBrush = compositor.CreateLinearGradientBrush();
        washBrush.MappingMode(winrt::Microsoft::UI::Composition::CompositionMappingMode::Absolute);
        for (auto const& entry : ramp) Stop(washBrush, entry.at, entry.at, 0.4f * settings.glow);
        wash = compositor.CreateSpriteVisual();
        wash.Brush(washBrush);
        ambient.Children().InsertAtTop(wash);
        // One or two colours: the group glow's unequal pools, the primary
        // (first colour, top left, where the tab strip starts) about 1.6
        // times the secondary (last colour, bottom right). Three colours: each
        // gets an equal share, so equal pools in the corners its third of the
        // window touches (the middle colour's band runs from the bottom-left
        // to the top-right corner, so it has one in each). Absolute mapping;
        // Layout places them.
        poolSpots.clear();
        if (settings.colors.size() == 3)
            poolSpots = {{.12f, .1f, 0.f, .5f}, {.9f, .12f, .5f, .5f}, {.1f, .9f, .5f, .5f}, {.88f, .9f, 1.f, .5f}};
        else
            poolSpots = {{.18f, .12f, 0.f, .62f}, {.84f, .88f, 1.f, .38f}};
        tilt = 0;
        slide = {0, 0};
        for (auto const& spot : poolSpots) {
            const float t = spot.t, peak = spot.peak;
            auto brush = compositor.CreateRadialGradientBrush();
            brush.MappingMode(winrt::Microsoft::UI::Composition::CompositionMappingMode::Absolute);
            for (auto [offset, level] : {std::pair{0.f, 1.f}, {.55f, .5f}, {1.f, 0.f}})
                Stop(brush, offset, t, peak * level * settings.glow);
            auto pool = compositor.CreateSpriteVisual();
            pool.Brush(brush);
            ambient.Children().InsertAtTop(pool);
            pools.push_back(brush);
            poolSprites.push_back(pool);
        }
        // Light catching the glass edge, above the frost so it stays crisp:
        // a thin stroke around the window lit from each corner at unequal
        // strengths (top left and bottom right brightest), lifted slightly
        // toward white, as the group outline reflection is.
        edge = compositor.CreateShapeVisual();
        outline = compositor.CreateRoundedRectangleGeometry();
        outline.Offset({.75f, .75f});
        outline.CornerRadius({8, 8});
        const float cornerPeak[] = {.5f, .22f, .22f, .42f};
        const float cornerT[] = {0.f, .5f, .5f, 1.f};
        for (int corner = 0; corner < 4; ++corner) {
            auto brush = compositor.CreateRadialGradientBrush();
            brush.MappingMode(winrt::Microsoft::UI::Composition::CompositionMappingMode::Absolute);
            for (auto [offset, level] : {std::pair{0.f, 1.f}, {.45f, .5f}, {1.f, 0.f}})
                Stop(brush, offset, cornerT[corner], cornerPeak[corner] * level * settings.glow, 0.1f);
            auto stroke = compositor.CreateSpriteShape(outline);
            stroke.StrokeThickness(1.5f);
            stroke.StrokeBrush(brush);
            edge.Shapes().Append(stroke);
            edges.push_back(brush);
        }
        edgeSurface = compositor.CreateVisualSurface();
        edgeSurface.SourceVisual(edge);
        edgePicture = compositor.CreateSpriteVisual();
        edgePicture.Brush(compositor.CreateSurfaceBrush(edgeSurface));
        if (!settings.Off(L"edge"))
            winrt::Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(
                scope.Children().GetAt(2).as<Controls::Grid>(), edgePicture);
        // Home's band: three wide glows across the width.
        for (size_t i = 0; i < 3; ++i) bandGlows.push_back(Glow(0.15f + 0.35f * float(i), band, 0.9f * settings.glow));
        winrt::Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(host, container);
        root.Children().InsertAt(0, scope);
        sizeChanged = root.SizeChanged([this](auto const&, auto const&) { Layout(); });
        themeChanged = root.ActualThemeChanged([this](auto const&, auto const&) { Recolor(); });
        Layout();
    }
    void Detach() {
        if (!Attached()) return;
        root.SizeChanged(sizeChanged);
        root.ActualThemeChanged(themeChanged);
        tinted.clear();
        uint32_t index{};
        if (root.Children().IndexOf(scope, index)) root.Children().RemoveAt(index);
        winrt::Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(scope.Children().GetAt(0),
                                                                                              nullptr);
        winrt::Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(scope.Children().GetAt(2),
                                                                                              nullptr);
        pools.clear();
        poolSprites.clear();
        washBrush = nullptr;
        wash = picture = nullptr;
        pictureSurface = nullptr;
        edges.clear();
        edge = nullptr;
        edgeSurface = nullptr;
        edgePicture = nullptr;
        outline = nullptr;
        bandGlows.clear();
        ambient = band = nullptr;
        compositor = nullptr;
        scope = nullptr;
        root = nullptr;
        home = false;
    }
    // Home appeared or went away. The band rises once per appearance and then
    // rests; nothing loops. Returns 1 when it animated, 2 when it was placed
    // at rest (Windows animations off), 0 otherwise.
    int Home(bool shown) {
        if (!Attached() || shown == home) return 0;
        home = shown;
        band.StopAnimation(L"Opacity");
        for (auto& glow : bandGlows) glow.StopAnimation(L"Offset");
        const bool animate = winrt::Windows::UI::ViewManagement::UISettings().AnimationsEnabled();
        if (shown && !Current().Off(L"drift")) Shift(animate);
        if (!shown) {
            auto fade = compositor.CreateScalarKeyFrameAnimation();
            fade.InsertKeyFrame(1, 0);
            fade.Duration(std::chrono::milliseconds(250));
            band.StartAnimation(L"Opacity", fade);
            return 0;
        }
        if (!animate) {
            band.Opacity(0.8f);
            PlaceBand(false);
            return 2;
        }
        if (Current().Off(L"band")) return 1;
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
        return 1;
    }

   private:
    // The palette through OKLab, so neighbouring colours (even complements)
    // blend through clean intermediate hues rather than grey. One colour gets
    // a gentle neighbour so the window still has some variation.
    static std::vector<RampStop> Ramp(std::vector<Color> const& colors, bool dark) {
        std::vector<Color> keys;
        for (auto const& color : colors) keys.push_back(Lift(color, dark));
        // A single colour gets a close partner: +15 degrees (wider turns
        // drifted, e.g. yellow into lime) and a step toward the theme's base
        // (lighter on light windows, deeper on dark), so one colour still has
        // visible depth. A neutral pick stays neutral and takes only the step.
        if (keys.size() == 1) {
            const Color base = dark ? Color{255, 0, 0, 0} : Color{255, 255, 255, 255};
            keys.push_back(Neutral(colors[0]) ? Mix(keys[0], base, 0.3) : Mix(Rotate(keys[0], 15), base, 0.35));
        }
        // Where each colour sits on the diagonal. A diagonal gradient's
        // position t = (x + y) / 2 in the window's normalized space does not
        // cover area evenly: the band through the middle is the longest. For
        // three colours, put the boundaries where the window's area splits
        // into thirds (2t^2 = 1/3, so t = 0.408 and 0.592), each colour solid
        // up to its blend, blending across the boundary.
        std::vector<RampStop> anchors;
        if (keys.size() == 3) {
            const float boundary = float(std::sqrt(1.0 / 6.0));  // 0.408
            const float half = 0.5f - boundary;                  // half the middle band
            anchors = {{0.f, keys[0]},
                       {boundary - half, keys[0]},
                       {0.5f, keys[1]},
                       {1.f - boundary + half, keys[2]},
                       {1.f, keys[2]}};
        } else {
            anchors = {{0.f, keys[0]}, {1.f, keys.back()}};
        }
        // Six OKLab steps per blend, so the compositor's sRGB interpolation
        // between stops follows OKLab closely.
        std::vector<RampStop> ramp;
        constexpr int steps = 6;
        for (size_t i = 0; i + 1 < anchors.size(); ++i) {
            const auto& from = anchors[i];
            const auto& to = anchors[i + 1];
            const bool same = from.color == to.color;
            for (int s = 0; s < (same ? 1 : steps); ++s) {
                const float f = float(s) / steps;
                ramp.push_back({from.at + (to.at - from.at) * f, Mix(from.color, to.color, f)});
            }
        }
        ramp.push_back(anchors.back());
        return ramp;
    }
    Color RampAt(float t) const {
        t = (std::clamp)(t, 0.0f, 1.0f);
        for (size_t i = 0; i + 1 < ramp.size(); ++i) {
            const auto& from = ramp[i];
            const auto& to = ramp[i + 1];
            if (t <= to.at) {
                const float span = to.at - from.at;
                return span > 0 ? Mix(from.color, to.color, (t - from.at) / span) : to.color;
            }
        }
        return ramp.back().color;
    }
    void Stop(winrt::Microsoft::UI::Composition::CompositionGradientBrush const& brush, float offset, float t,
              float alpha, float whiten = 0) {
        auto stop = compositor.CreateColorGradientStop(offset, Paint(t, alpha, whiten));
        brush.ColorStops().Append(stop);
        tinted.push_back({stop, t, alpha, whiten});
    }
    Color Paint(float t, float alpha, float whiten) const {
        Color c = whiten > 0 ? Mix(RampAt(t), Color{255, 255, 255, 255}, whiten) : RampAt(t);
        c.A = uint8_t(std::lround(255 * (std::clamp)(alpha, 0.f, 1.f)));
        return c;
    }
    void Recolor() {
        const bool now = root.ActualTheme() == winrt::Microsoft::UI::Xaml::ElementTheme::Dark;
        if (now == dark) return;
        dark = now;
        ramp = Ramp(Current().colors, dark);
        for (auto const& entry : tinted) entry.stop.Color(Paint(entry.t, entry.alpha, entry.whiten));
    }
    Sprite Glow(float t, winrt::Microsoft::UI::Composition::ContainerVisual const& parent, float strength) {
        auto brush = compositor.CreateRadialGradientBrush();
        auto stop = [&](float offset, float alpha) { Stop(brush, offset, t, alpha * strength); };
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
    // The picture's place: its margin pulled back into the window, plus the
    // current slide.
    winrt::Windows::Foundation::Numerics::float3 PictureOffset() const {
        return {-marginX + slide.x * width, -marginY + slide.y * height, 0};
    }
    // A new arrangement, different enough from the last to notice, reached
    // with a slow ease (or at once when Windows animations are off).
    void Shift(bool animate) {
        std::uniform_real_distribution<float> turn(-maxTilt, maxTilt), move(-maxSlide, maxSlide);
        float next = turn(random);
        for (int i = 0; i < 8 && std::abs(next - tilt) < 0.1f; ++i) next = turn(random);
        tilt = next;
        slide = {move(random), move(random)};
        picture.StopAnimation(L"RotationAngle");
        picture.StopAnimation(L"Offset");
        if (!animate || !width) {
            picture.RotationAngle(tilt);
            picture.Offset(PictureOffset());
            return;
        }
        const auto ease = compositor.CreateCubicBezierEasingFunction({0.4f, 0}, {0.2f, 1});
        auto turning = compositor.CreateScalarKeyFrameAnimation();
        turning.InsertKeyFrame(1, tilt, ease);
        turning.Duration(std::chrono::milliseconds(2200));
        picture.StartAnimation(L"RotationAngle", turning);
        auto sliding = compositor.CreateVector3KeyFrameAnimation();
        sliding.InsertKeyFrame(1, PictureOffset(), ease);
        sliding.Duration(std::chrono::milliseconds(2200));
        picture.StartAnimation(L"Offset", sliding);
    }
    void Layout() {
        if (!Attached()) return;
        width = float(root.ActualWidth());
        height = float(root.ActualHeight());
        scope.Width(width);
        scope.Height(height);
        // The group glow's pool geometry: overlapping ellipses sized to the
        // window's shape. Two pools are wide; four stay closer to their corner
        // so each colour's light stays in its own third.
        // The picture covers the window however far it turns and slides: the
        // turned window's half-extents plus the largest slide.
        const float sine = std::sin(maxTilt), cosine = std::cos(maxTilt);
        marginX = (std::max)(0.f, 0.5f * width * cosine + 0.5f * height * sine - 0.5f * width) + maxSlide * width + 2;
        marginY = (std::max)(0.f, 0.5f * width * sine + 0.5f * height * cosine - 0.5f * height) + maxSlide * height + 2;
        const winrt::Windows::Foundation::Numerics::float2 full{(std::max)(1.f, width + 2 * marginX),
                                                                (std::max)(1.f, height + 2 * marginY)};
        ambient.Size(full);
        pictureSurface.SourceSize(full);
        picture.Size(full);
        picture.CenterPoint({full.x / 2, full.y / 2, 0});
        picture.StopAnimation(L"RotationAngle");
        picture.StopAnimation(L"Offset");
        picture.RotationAngle(tilt);
        picture.Offset(PictureOffset());
        // The wash runs along the window's own diagonal (clamped beyond it).
        wash.Size(full);
        washBrush.StartPoint({marginX, marginY});
        washBrush.EndPoint({marginX + width, marginY + height});
        const float reachX = pools.size() > 2 ? 0.55f : 0.95f, reachY = pools.size() > 2 ? 0.7f : 1.2f;
        for (size_t i = 0; i < pools.size(); ++i) {
            poolSprites[i].Size(full);
            pools[i].EllipseCenter({marginX + poolSpots[i].x * width, marginY + poolSpots[i].y * height});
            pools[i].EllipseRadius({(std::max)(1.f, reachX * width), (std::max)(1.f, reachY * height)});
        }
        edge.Size({width, height});
        edgeSurface.SourceSize({(std::max)(1.f, width), (std::max)(1.f, height)});
        edgePicture.Size({width, height});
        outline.Size({(std::max)(0.f, width - 1.5f), (std::max)(0.f, height - 1.5f)});
        for (int corner = 0; corner < 4; ++corner) {
            edges[corner].EllipseCenter({corner % 2 ? width : 0.f, corner / 2 ? height : 0.f});
            edges[corner].EllipseRadius({(std::max)(1.f, 0.45f * width), (std::max)(1.f, 0.6f * height)});
        }
        if (home) {
            for (auto& glow : bandGlows) glow.StopAnimation(L"Offset");
            PlaceBand(false);
        } else
            PlaceBand(true);
    }
};
}  // namespace NativeThemeGlow
