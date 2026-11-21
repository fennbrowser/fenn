#pragma once
#include "CommandMenuModel.h"
#include "JsonValidation.h"
#include "shell_core.h"

// WinUI objects only. ShellCore validates independent opening/revision/action
// identity; Firefox owns profiles, policy, accounts, launches and confirmations.
struct NativeProfileMenu {
    using Object = winrt::Windows::Data::Json::JsonObject;
    using Button = Microsoft::UI::Xaml::Controls::Button;
    ShellCore* core{};
    bool enabled{};
    uint32_t opening{};
    Button anchor{nullptr};
    Microsoft::UI::Xaml::Controls::MenuFlyout flyout{nullptr};
    std::function<void(wchar_t const*, uint32_t, Button const&)> dispatch;
    std::function<void()> afterClose;
    std::shared_ptr<int> lifetime = std::make_shared<int>(0), openingLifetime;
    ~NativeProfileMenu() {
        lifetime.reset();
        Close();
    }
    using Model = NativeCommandMenuModel;
    // ShellCore decodes and validates the whole description (src/command_menu.rs).
    static Model Read(Object const& snapshot) {
        return Model::Read(snapshot, L"profileMenu", SHELL_COMMAND_MENU_KIND_PROFILE);
    }
    bool Resolve(Model const& model) {
        auto const& view = model.View();
        if (!view.has_session) return false;
        auto ids = model.Actions();
        auto const& fingerprint = model.fingerprint;
        bool changed{};
        winrt::check_hresult(shell_core_profile_menu_resolve(core, view.session, view.revision, ids.data(), ids.size(),
                                                             reinterpret_cast<uint16_t const*>(fingerprint.c_str()),
                                                             fingerprint.size(), &changed) == SHELL_STATUS_OK
                                 ? S_OK
                                 : E_INVALIDARG);
        return changed;
    }
    void Close() {
        opening = 0;
        afterClose = {};
        openingLifetime.reset();
        if (core) shell_core_profile_menu_dismiss(core);
        if (flyout) flyout.Hide();
        flyout = nullptr;
        anchor = nullptr;
    }
    void Open(Button const& button) {
        if (!enabled || !core || !dispatch) return;
        if (opening) {
            auto command = L"profile-menu:dismiss:" + std::to_wstring(opening);
            dispatch(command.c_str(), 0, anchor);
            Close();
            return;
        }
        uint32_t session{};
        if (shell_core_profile_menu_open(core, &session) != SHELL_STATUS_OK || !session) return;
        opening = session;
        anchor = button;
        openingLifetime = std::make_shared<int>(0);
        dispatch((L"profile-menu:open:" + std::to_wstring(session)).c_str(), 0, button);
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
        winrt::check_hresult(shell_core_profile_menu_accept(core, session, revision, ids.data(), ids.size(),
                                                            reinterpret_cast<uint16_t const*>(fingerprint.c_str()),
                                                            fingerprint.size(), &changed) == SHELL_STATUS_OK
                                 ? S_OK
                                 : E_INVALIDARG);
        if (!changed) return;
        // A profile/account mutation dismisses the opening in Firefox. Never
        // clear/repopulate a MenuFlyout while its previous instance is closing.
        if (flyout) return;
        flyout = MenuFlyout();
        flyout.ShouldConstrainToRootBounds(false);
        flyout.Placement(anchor.FlowDirection() == FlowDirection::RightToLeft
                             ? Primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft
                             : Primitives::FlyoutPlacementMode::BottomEdgeAlignedRight);
        Automation::AutomationProperties::SetName(flyout, model.Label());
        flyout.Closed([this, session, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const&) {
            if (alive.expired() || opening != session) return;
            auto send = std::move(afterClose);
            afterClose = {};
            opening = 0;
            shell_core_profile_menu_dismiss(core);
            if (send)
                anchor.DispatcherQueue().TryEnqueue(std::move(send));
            else if (dispatch)
                dispatch((L"profile-menu:dismiss:" + std::to_wstring(session)).c_str(), 0, anchor);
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
            MenuFlyoutItemBase base{nullptr};
            if (entry.checked) {
                ToggleMenuFlyoutItem item;
                item.Text(Model::Label(entry));
                item.IsChecked(true);
                item.IsEnabled(false);
                base = item;
            } else {
                MenuFlyoutItem item;
                item.Text(Model::Label(entry));
                item.IsEnabled(entry.enabled);
                auto activate = [this, session, revision, id, alive = std::weak_ptr<int>(lifetime),
                                 current = std::weak_ptr<int>(openingLifetime)] {
                    if (alive.expired() || current.expired() || opening != session) return;
                    bool accepted{};
                    if (shell_core_profile_menu_activate(core, session, revision, id, &accepted) != SHELL_STATUS_OK ||
                        !accepted)
                        return;
                    auto command = L"profile-menu:invoke:" + std::to_wstring(session) + L":" +
                                   std::to_wstring(revision) + L":" + std::to_wstring(id);
                    afterClose = [this, command, source = anchor, alive, current] {
                        if (!alive.expired() && !current.expired() && enabled && dispatch)
                            dispatch(command.c_str(), 0, source);
                    };
                    if (flyout) flyout.Hide();
                };
                item.Click([activate](auto const&, auto const&) { activate(); });
                // Stock Click runs first. In a later window, WinUI's delayed exits from a stale pointer
                // record can clear the item's pressed state even with capture (as in the back/forward
                // menu): recover only a captured left press released inside this same item. ShellCore
                // consumes the activation once.
                auto mouseArmed = std::make_shared<bool>(false);
                item.AddHandler(
                    UIElement::PointerPressedEvent(),
                    winrt::box_value(Microsoft::UI::Xaml::Input::PointerEventHandler(
                        [mouseArmed](auto const& sender, auto const& args) {
                            if (args.Pointer().PointerDeviceType() == Microsoft::UI::Input::PointerDeviceType::Mouse &&
                                args.GetCurrentPoint(nullptr).Properties().IsLeftButtonPressed())
                                *mouseArmed = sender.template as<MenuFlyoutItemBase>().CapturePointer(args.Pointer());
                        })),
                    true);
                item.AddHandler(
                    UIElement::PointerReleasedEvent(),
                    winrt::box_value(Microsoft::UI::Xaml::Input::PointerEventHandler(
                        [activate, mouseArmed](auto const& sender, auto const& args) {
                            if (args.Pointer().PointerDeviceType() != Microsoft::UI::Input::PointerDeviceType::Mouse)
                                return;
                            auto row = sender.template as<MenuFlyoutItemBase>();
                            auto point = args.GetCurrentPoint(row);
                            auto p = point.Position();
                            const bool armed = std::exchange(*mouseArmed, false);
                            if (armed &&
                                point.Properties().PointerUpdateKind() ==
                                    Microsoft::UI::Input::PointerUpdateKind::LeftButtonReleased &&
                                p.X >= 0 && p.Y >= 0 && p.X < row.ActualWidth() && p.Y < row.ActualHeight())
                                activate();
                            row.ReleasePointerCapture(args.Pointer());
                        })),
                    true);
                item.PointerCanceled([mouseArmed](auto const&, auto const&) { *mouseArmed = false; });
                base = item;
            }
            Automation::AutomationProperties::SetAutomationId(base, L"FennProfileMenu-" + key);
            flyout.Items().Append(base);
        }
        flyout.ShowAt(anchor);
    }
};
