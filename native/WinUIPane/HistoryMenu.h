#pragma once
#include "CommandMenuModel.h"
#include "JsonValidation.h"
#include "shell_core.h"

// WinUI object lifetime only; Rust validates openings/actions, Firefox owns history.
struct NativeHistoryMenu {
    using Object = winrt::Windows::Data::Json::JsonObject;
    using Button = Microsoft::UI::Xaml::Controls::Button;
    ShellCore* core{};
    bool enabled{};
    uint32_t opening{};
    Microsoft::UI::Xaml::Controls::MenuFlyout flyout{nullptr};
    std::function<void(wchar_t const*, uint32_t, Button const&)> dispatch;
    std::shared_ptr<int> lifetime = std::make_shared<int>(0);
    ~NativeHistoryMenu() {
        lifetime.reset();
        if (flyout) flyout.Hide();
    }
    using Model = NativeCommandMenuModel;
    // ShellCore decodes and validates the whole description (src/command_menu.rs).
    static Model Read(Object const& snapshot) {
        return Model::Read(snapshot, L"historyMenu", SHELL_COMMAND_MENU_KIND_HISTORY);
    }
    bool Resolve(Model const& model) {
        auto const& view = model.View();
        if (!view.has_session) return false;
        auto ids = model.Actions();
        auto const& fingerprint = model.fingerprint;
        bool changed{};
        winrt::check_hresult(shell_core_surface_menu_resolve(core, view.session, view.revision, ids.data(), ids.size(),
                                                             reinterpret_cast<uint16_t const*>(fingerprint.c_str()),
                                                             fingerprint.size(), &changed) == SHELL_STATUS_OK
                                 ? S_OK
                                 : E_INVALIDARG);
        return changed;
    }
    void Close() {
        opening = 0;
        if (core) shell_core_surface_menu_dismiss(core);
        if (flyout) flyout.Hide();
        flyout = nullptr;
    }
    void Open(Button const& button) {
        using namespace Microsoft::UI::Xaml::Controls;
        if (flyout && flyout.IsOpen()) {
            flyout.Hide();
            return;
        }
        uint32_t session{};
        winrt::check_hresult(shell_core_surface_menu_open(core, &session) == SHELL_STATUS_OK ? S_OK : E_FAIL);
        if (!session) return;
        opening = session;
        flyout = MenuFlyout();
        flyout.Placement(button.FlowDirection() == Microsoft::UI::Xaml::FlowDirection::RightToLeft
                             ? Microsoft::UI::Xaml::Controls::Primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft
                             : Microsoft::UI::Xaml::Controls::Primitives::FlyoutPlacementMode::BottomEdgeAlignedRight);
        MenuFlyoutItem pending;
        pending.Text(L"…");
        pending.IsEnabled(false);
        flyout.Items().Append(pending);
        flyout.Closed([this, button, session, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const&) {
            if (alive.expired() || opening != session) return;
            opening = 0;
            shell_core_surface_menu_dismiss(core);
            if (dispatch) dispatch((L"history-menu:dismiss:" + std::to_wstring(session)).c_str(), 0, button);
        });
        flyout.ShowAt(button);
        if (dispatch) dispatch((L"history-menu:open:" + std::to_wstring(session)).c_str(), 0, button);
    }
    void Apply(Model const& model, bool visible, Button const& button, bool publish) {
        auto const& view = model.View();
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        enabled = visible && view.enabled;
        if (!enabled) {
            if (opening || flyout) Close();
            return;
        }
        if (opening && view.has_closed && view.closed == opening) {
            Close();
            return;
        }
        if (!view.has_session) {
            if (opening && flyout && flyout.Items().Size() > 1) Close();
            return;
        }
        const auto session = view.session, revision = view.revision;
        if (!publish || !opening || opening != session || !flyout || !flyout.IsOpen()) return;
        auto ids = model.Actions();
        auto const& fingerprint = model.fingerprint;
        bool changed{};
        winrt::check_hresult(shell_core_surface_menu_accept(core, session, revision, ids.data(), ids.size(),
                                                            reinterpret_cast<uint16_t const*>(fingerprint.c_str()),
                                                            fingerprint.size(), &changed) == SHELL_STATUS_OK
                                 ? S_OK
                                 : E_INVALIDARG);
        if (!changed) return;
        flyout.Items().Clear();
        for (auto const& entry : model) {
            if (entry.separator) {
                flyout.Items().Append(MenuFlyoutSeparator());
                continue;
            }
            MenuFlyoutItem item;
            item.Text(Model::Label(entry));
            item.IsEnabled(entry.enabled);
            auto id = entry.id;
            Automation::AutomationProperties::SetAutomationId(item, L"FennHistoryMenu-" + winrt::to_hstring(id));
            auto invoke = [this, button, session, revision, id, alive = std::weak_ptr<int>(lifetime)](bool middle) {
                if (alive.expired()) return;
                bool accepted{};
                if (shell_core_surface_menu_activate(core, session, revision, id, &accepted) != SHELL_STATUS_OK ||
                    !accepted)
                    return;
                auto modifiers =
                    ((GetKeyState(VK_CONTROL) & 0x8000) ? 1u : 0u) | ((GetKeyState(VK_MENU) & 0x8000) ? 2u : 0u) |
                    ((GetKeyState(VK_SHIFT) & 0x8000) ? 4u : 0u) | ((GetKeyState(VK_LWIN) & 0x8000) ? 8u : 0u);
                if (dispatch)
                    dispatch((std::wstring(middle ? L"history-menu:middle:" : L"history-menu:invoke:") +
                              std::to_wstring(session) + L":" + std::to_wstring(revision) + L":" + std::to_wstring(id))
                                 .c_str(),
                             modifiers, button);
                if (middle && flyout) flyout.Hide();
            };
            item.Click([invoke](auto const&, auto const&) { invoke(false); });
            if (entry.navigable)
                item.AddHandler(UIElement::PointerReleasedEvent(),
                                winrt::box_value(winrt::Microsoft::UI::Xaml::Input::PointerEventHandler(
                                    [invoke](auto const&, auto const& args) {
                                        if (args.GetCurrentPoint(nullptr).Properties().PointerUpdateKind() ==
                                            winrt::Microsoft::UI::Input::PointerUpdateKind::MiddleButtonReleased) {
                                            args.Handled(true);
                                            invoke(true);
                                        }
                                    })),
                                true);
            flyout.Items().Append(item);
        }
    }
};
