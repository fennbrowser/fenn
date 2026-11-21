#pragma once
#include "CommandMenuModel.h"
#include "JsonValidation.h"
#include "shell_core.h"

// Stock WinUI presentation only; Firefox owns session history and navigation.
// ShellCore validates independent opening/revision/action identity.
struct NativeBackForwardMenu {
    using Object = winrt::Windows::Data::Json::JsonObject;
    using Button = Microsoft::UI::Xaml::Controls::Primitives::ButtonBase;
    ShellCore* core{};
    bool enabled{}, keyboardActivation{};
    winrt::hstring direction;
    std::map<uint32_t, Microsoft::UI::Xaml::Controls::MenuFlyoutItemBase> controls;
    struct PageIcon {
        Microsoft::UI::Xaml::Controls::MenuFlyoutItem item{nullptr};
        Microsoft::UI::Xaml::Controls::ImageIcon image;
        Microsoft::UI::Xaml::Controls::FontIcon fallback;
        bool showingImage{};
    };
    std::map<uint32_t, PageIcon> icons;
    uint32_t opening{}, currentRevision{}, hoveredId{};
    Button anchor{nullptr};
    Microsoft::UI::Xaml::Controls::MenuFlyout flyout{nullptr};
    std::function<void(wchar_t const*, uint32_t, Button const&)> dispatch;
    std::function<void()> afterClose;
    std::function<void(bool)> tooltipState;
    std::shared_ptr<int> lifetime = std::make_shared<int>(0), openingLifetime;
    ~NativeBackForwardMenu() {
        lifetime.reset();
        Close();
    }
    using Model = NativeCommandMenuModel;
    // ShellCore decodes and validates the whole description (src/command_menu.rs).
    static Model Read(Object const& snapshot) {
        return Model::Read(snapshot, L"backForwardMenu", SHELL_COMMAND_MENU_KIND_BACK_FORWARD);
    }
    static void SetImage(PageIcon& icon, ShellCommandMenuItem const& entry) {
        if (auto bitmap = Model::Image(entry)) {
            icon.image.Source(bitmap);
            if (!icon.showingImage) {
                icon.item.Icon(icon.image);
                icon.showingImage = true;
            }
        } else if (icon.showingImage) {
            icon.item.Icon(icon.fallback);
            icon.image.Source(nullptr);
            icon.showingImage = false;
        }
    }
    bool Resolve(Model const& model) {
        auto const& view = model.View();
        if (!view.has_session) return false;
        auto ids = model.Actions();
        auto const& fingerprint = model.fingerprint;
        bool changed{};
        winrt::check_hresult(
            shell_core_back_forward_menu_resolve(core, view.session, view.revision, ids.data(), ids.size(),
                                                 reinterpret_cast<uint16_t const*>(fingerprint.c_str()),
                                                 fingerprint.size(), &changed) == SHELL_STATUS_OK
                ? S_OK
                : E_INVALIDARG);
        return changed;
    }
    void LightDismiss() {
        if (flyout)
            flyout.Hide();
        else if (opening) {
            if (dispatch) dispatch((L"back-forward-menu:dismiss:" + std::to_wstring(opening)).c_str(), 0, anchor);
            Close();
        }
    }
    void Close() {
        icons.clear();
        controls.clear();
        hoveredId = 0;
        opening = 0;
        afterClose = {};
        openingLifetime.reset();
        if (core) shell_core_back_forward_menu_dismiss(core);
        if (flyout) flyout.Hide();
        if (tooltipState) tooltipState(false);
        flyout = nullptr;
        anchor = nullptr;
    }
    bool Owns(Microsoft::UI::Xaml::DependencyObject const& target) const {
        if (!opening || !flyout) return false;
        for (auto const& item : flyout.Items())
            if (item == target) return true;
        return false;
    }
    void Open(Button const& button, wchar_t const* source) {
        if (!enabled || !core || !dispatch) return;
        if (opening) {
            auto command = L"back-forward-menu:dismiss:" + std::to_wstring(opening);
            dispatch(command.c_str(), 0, anchor);
            Close();
            return;
        }
        uint32_t session{};
        if (shell_core_back_forward_menu_open(core, &session) != SHELL_STATUS_OK || !session) return;
        opening = session;
        hoveredId = 0;
        anchor = button;
        direction = source;
        openingLifetime = std::make_shared<int>(0);
        if (tooltipState) tooltipState(true);
        dispatch((L"back-forward-menu:open:" + std::to_wstring(session) + L":" + direction).c_str(), 0, button);
    }
    void Apply(Model const& model, bool visible, bool publish) {
        auto const& view = model.View();
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        enabled = visible && view.enabled;
        if (!enabled || (opening && view.has_closed && view.closed == opening)) {
            Close();
            return;
        }
        if (!publish || !opening || !view.has_session || view.session != opening) return;
        const auto session = opening, revision = view.revision;
        auto ids = model.Actions();
        auto const& fingerprint = model.fingerprint;
        bool changed{};
        winrt::check_hresult(shell_core_back_forward_menu_accept(core, session, revision, ids.data(), ids.size(),
                                                                 reinterpret_cast<uint16_t const*>(fingerprint.c_str()),
                                                                 fingerprint.size(), &changed) == SHELL_STATUS_OK
                                 ? S_OK
                                 : E_INVALIDARG);
        if (!changed) return;
        currentRevision = revision;
        // A new description updates metadata in place. Structural history changes
        // revoke the opening in Firefox; never reuse controls across openings.
        if (flyout) {
            for (auto const& entry : model) {
                if (entry.separator) continue;
                auto found = icons.find(entry.id);
                if (found != icons.end()) SetImage(found->second, entry);
            }
            return;
        }
        flyout = MenuFlyout();
        flyout.XamlRoot(anchor.XamlRoot());
        flyout.ShouldConstrainToRootBounds(false);
        flyout.Placement(anchor.FlowDirection() == FlowDirection::RightToLeft
                             ? Primitives::FlyoutPlacementMode::BottomEdgeAlignedRight
                             : Primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft);
        Automation::AutomationProperties::SetName(flyout, model.Label());
        flyout.Closed([this, session, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const&) {
            if (alive.expired() || opening != session) return;
            auto send = std::move(afterClose);
            afterClose = {};
            hoveredId = 0;
            opening = 0;
            shell_core_back_forward_menu_dismiss(core);
            if (send)
                anchor.DispatcherQueue().TryEnqueue(std::move(send));
            else if (dispatch)
                dispatch((L"back-forward-menu:dismiss:" + std::to_wstring(session)).c_str(), 0, anchor);
            if (tooltipState) tooltipState(false);
            icons.clear();
            controls.clear();
            flyout = nullptr;
            anchor = nullptr;
        });
        for (auto const& entry : model) {
            if (entry.separator) {
                flyout.Items().Append(MenuFlyoutSeparator());
                continue;
            }
            auto id = entry.id;
            auto key = Model::Key(entry);
            auto modifiers = std::make_shared<uint32_t>(0);
            auto mouseArmed = std::make_shared<bool>(false);
            auto activate = [this, session, id, modifiers, alive = std::weak_ptr<int>(lifetime),
                             current = std::weak_ptr<int>(openingLifetime)](bool middle) {
                if (alive.expired() || current.expired() || opening != session) return;
                const auto revision = currentRevision;
                bool accepted{};
                if (shell_core_back_forward_menu_activate(core, session, revision, id, &accepted) != SHELL_STATUS_OK ||
                    !accepted)
                    return;
                auto command = std::wstring(middle ? L"back-forward-menu:middle:" : L"back-forward-menu:invoke:") +
                               std::to_wstring(session) + L":" + std::to_wstring(revision) + L":" + std::to_wstring(id);
                afterClose = [this, command, source = anchor, alive, current, value = *modifiers] {
                    if (!alive.expired() && !current.expired() && enabled && dispatch)
                        dispatch(command.c_str(), value, source);
                };
                flyout.Hide();
            };
            MenuFlyoutItemBase base{nullptr};
            if (entry.checkable) {
                ToggleMenuFlyoutItem item;
                item.Text(Model::Label(entry));
                item.IsChecked(entry.checked);
                item.IsEnabled(entry.enabled);
                item.Click([activate](auto const&, auto const&) { activate(false); });
                base = item;
            } else {
                MenuFlyoutItem item;
                item.Text(Model::Label(entry));
                item.IsEnabled(entry.enabled);
                item.Click([activate](auto const&, auto const&) { activate(false); });
                base = item;
            }
            auto hover = [this, session, id, alive = std::weak_ptr<int>(lifetime),
                          current = std::weak_ptr<int>(openingLifetime)] {
                if (alive.expired() || current.expired() || opening != session || !dispatch || hoveredId == id) return;
                hoveredId = id;
                dispatch((L"back-forward-menu:hover:" + std::to_wstring(session) + L":" +
                          std::to_wstring(currentRevision) + L":" + std::to_wstring(id))
                             .c_str(),
                         0, anchor);
            };
            // Keep the active row's destination until another row becomes active
            // or the menu closes. Routed exits during popup transitions must not
            // alternate browser status and disrupt the stock item's capture.
            base.PointerEntered([hover](auto const&, auto const&) { hover(); });
            base.GotFocus([this, hover, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const&) {
                if (!alive.expired() && keyboardActivation) hover();
            });
            controls.insert_or_assign(id, base);
            // Reserve the stock icon column with a theme-aware default. Once
            // decoded, retain the ImageIcon and update its source in place.
            if (!entry.checked) {
                PageIcon icon;
                icon.item = base.as<MenuFlyoutItem>();
                icon.image.Width(16);
                icon.image.Height(16);
                icon.fallback.FontSize(16);
                icon.fallback.Glyph(L"\xE774");
                Automation::AutomationProperties::SetAccessibilityView(icon.image,
                                                                       Automation::Peers::AccessibilityView::Raw);
                Automation::AutomationProperties::SetAccessibilityView(icon.fallback,
                                                                       Automation::Peers::AccessibilityView::Raw);
                icon.item.Icon(icon.fallback);
                SetImage(icon, entry);
                icons.insert_or_assign(id, icon);
            }
            Automation::AutomationProperties::SetHelpText(base, Model::Tooltip(entry));
            // Stock Click runs first. Delayed cross-popup exits can clear its
            // pressed state even with capture; recover only a captured left
            // press released inside this same item. ShellCore consumes once.
            base.AddHandler(
                UIElement::PointerReleasedEvent(),
                winrt::box_value(Microsoft::UI::Xaml::Input::PointerEventHandler(
                    [activate, mouseArmed](auto const& sender, auto const& args) {
                        auto item = sender.template as<MenuFlyoutItemBase>();
                        auto point = args.GetCurrentPoint(item);
                        auto kind = point.Properties().PointerUpdateKind();
                        if (kind == Microsoft::UI::Input::PointerUpdateKind::MiddleButtonReleased) {
                            args.Handled(true);
                            activate(true);
                        }
                        if (args.Pointer().PointerDeviceType() == Microsoft::UI::Input::PointerDeviceType::Mouse) {
                            const bool armed = std::exchange(*mouseArmed, false);
                            auto p = point.Position();
                            if (armed && kind == Microsoft::UI::Input::PointerUpdateKind::LeftButtonReleased &&
                                p.X >= 0 && p.Y >= 0 && p.X < item.ActualWidth() && p.Y < item.ActualHeight())
                                activate(false);
                            item.ReleasePointerCapture(args.Pointer());
                        }
                    })),
                true);
            base.PointerCanceled([mouseArmed](auto const&, auto const&) { *mouseArmed = false; });
            base.AddHandler(
                UIElement::PointerPressedEvent(),
                winrt::box_value(Microsoft::UI::Xaml::Input::PointerEventHandler(
                    [this, modifiers, mouseArmed, alive = std::weak_ptr<int>(lifetime)](auto const& sender,
                                                                                        auto const& args) {
                        if (!alive.expired()) {
                            keyboardActivation = false;
                            *modifiers = uint32_t(args.KeyModifiers()) & 15u;
                            if (args.Pointer().PointerDeviceType() == Microsoft::UI::Input::PointerDeviceType::Mouse &&
                                args.GetCurrentPoint(nullptr).Properties().IsLeftButtonPressed())
                                *mouseArmed = sender.template as<MenuFlyoutItemBase>().CapturePointer(args.Pointer());
                        }
                    })),
                true);
            base.PreviewKeyDown([this, modifiers, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const&) {
                if (!alive.expired()) {
                    keyboardActivation = true;
                    *modifiers =
                        ((GetKeyState(VK_CONTROL) & 0x8000) ? 1u : 0u) | ((GetKeyState(VK_MENU) & 0x8000) ? 2u : 0u) |
                        ((GetKeyState(VK_SHIFT) & 0x8000) ? 4u : 0u) | ((GetKeyState(VK_LWIN) & 0x8000) ? 8u : 0u);
                }
            });
            Automation::AutomationProperties::SetAutomationId(base, L"FennBackForwardMenu-" + key);
            flyout.Items().Append(base);
        }
        Primitives::FlyoutShowOptions options;
        options.Placement(flyout.Placement());
        options.ShowMode(Primitives::FlyoutShowMode::Standard);
        flyout.ShowAt(anchor, options);
    }
};
