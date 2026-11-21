#pragma once
#include "CommandMenuModel.h"
#include "JsonValidation.h"
#include "shell_core.h"

// WinUI objects only. ShellCore validates independent opening/revision/action
// identity; Firefox owns developer membership, tool commands and browser policy.
struct NativeDeveloperMenu {
    using Object = winrt::Windows::Data::Json::JsonObject;
    using Button = Microsoft::UI::Xaml::Controls::Primitives::ButtonBase;
    ShellCore* core{};
    bool enabled{}, keyboardActivation{};
    uint32_t opening{};
    Button anchor{nullptr};
    Microsoft::UI::Xaml::Controls::MenuFlyout flyout{nullptr};
    std::function<void(wchar_t const*, uint32_t, Button const&)> dispatch;
    std::function<void()> afterClose;
    std::shared_ptr<int> lifetime = std::make_shared<int>(0), openingLifetime;
    ~NativeDeveloperMenu() {
        lifetime.reset();
        Close();
    }
    using Model = NativeCommandMenuModel;
    // ShellCore decodes and validates the whole description (src/command_menu.rs).
    static Model Read(Object const& snapshot) {
        return Model::Read(snapshot, L"developerMenu", SHELL_COMMAND_MENU_KIND_DEVELOPER);
    }
    bool Resolve(Model const& model) {
        auto const& view = model.View();
        if (!view.has_session) return false;
        auto ids = model.Actions();
        auto const& fingerprint = model.fingerprint;
        bool changed{};
        winrt::check_hresult(shell_core_developer_menu_resolve(core, view.session, view.revision, ids.data(),
                                                               ids.size(),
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
        if (core) shell_core_developer_menu_dismiss(core);
        if (flyout) flyout.Hide();
        flyout = nullptr;
        anchor = nullptr;
    }
    bool Owns(Microsoft::UI::Xaml::DependencyObject const& target) const {
        if (!opening || !flyout) return false;
        for (auto const& item : flyout.Items())
            if (item == target) return true;
        return false;
    }
    void Open(Button const& button) {
        if (!enabled || !core || !dispatch) return;
        if (opening) {
            auto command = L"developer-menu:dismiss:" + std::to_wstring(opening);
            dispatch(command.c_str(), 0, anchor);
            Close();
            return;
        }
        uint32_t session{};
        if (shell_core_developer_menu_open(core, &session) != SHELL_STATUS_OK || !session) return;
        opening = session;
        anchor = button;
        openingLifetime = std::make_shared<int>(0);
        dispatch((L"developer-menu:open:" + std::to_wstring(session)).c_str(), 0, button);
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
        winrt::check_hresult(shell_core_developer_menu_accept(core, session, revision, ids.data(), ids.size(),
                                                              reinterpret_cast<uint16_t const*>(fingerprint.c_str()),
                                                              fingerprint.size(), &changed) == SHELL_STATUS_OK
                                 ? S_OK
                                 : E_INVALIDARG);
        if (!changed) return;
        // An developer/command mutation dismisses the opening in Firefox. Never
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
            shell_core_developer_menu_dismiss(core);
            if (send)
                anchor.DispatcherQueue().TryEnqueue(std::move(send));
            else if (dispatch)
                dispatch((L"developer-menu:dismiss:" + std::to_wstring(session)).c_str(), 0, anchor);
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
            auto activate = [this, session, revision, id, modifiers, alive = std::weak_ptr<int>(lifetime),
                             current = std::weak_ptr<int>(openingLifetime)](auto const&, auto const&) {
                if (alive.expired() || current.expired() || opening != session) return;
                bool accepted{};
                if (shell_core_developer_menu_activate(core, session, revision, id, &accepted) != SHELL_STATUS_OK ||
                    !accepted)
                    return;
                auto command = L"developer-menu:invoke:" + std::to_wstring(session) + L":" + std::to_wstring(revision) +
                               L":" + std::to_wstring(id);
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
                item.Click(activate);
                base = item;
            } else {
                MenuFlyoutItem item;
                item.Text(Model::Label(entry));
                item.IsEnabled(entry.enabled);
                item.Click(activate);
                base = item;
            }
            base.AddHandler(UIElement::PointerPressedEvent(),
                            winrt::box_value(Microsoft::UI::Xaml::Input::PointerEventHandler(
                                [this, modifiers, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const& args) {
                                    if (!alive.expired()) {
                                        keyboardActivation = false;
                                        *modifiers = uint32_t(args.KeyModifiers()) & 15u;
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
            Automation::AutomationProperties::SetAutomationId(base, L"FennDeveloperMenu-" + key);
            flyout.Items().Append(base);
        }
        flyout.ShowAt(anchor);
    }
};
