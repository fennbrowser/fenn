#pragma once
#include "CommandMenuModel.h"
#include "JsonValidation.h"
#include "shell_core.h"

// WinUI controls only. Firefox owns group inventory, eligibility and operations;
// ShellCore owns opening/revision identity and single-use activation.
struct NativeTabGroupsMenu {
    using Object = winrt::Windows::Data::Json::JsonObject;
    using Button = Microsoft::UI::Xaml::Controls::Primitives::ButtonBase;
    ShellCore* core{};
    bool enabled{}, keyboardActivation{};
    uint32_t opening{};
    Button anchor{nullptr};
    Microsoft::UI::Xaml::Controls::Flyout flyout{nullptr};
    std::vector<Microsoft::UI::Xaml::Controls::MenuFlyout> contexts;
    std::function<void(wchar_t const*, uint32_t, Button const&)> dispatch;
    std::function<void()> afterClose;
    std::shared_ptr<int> lifetime = std::make_shared<int>(0), openingLifetime;
    ~NativeTabGroupsMenu() {
        lifetime.reset();
        Close();
    }
    using Model = NativeCommandMenuModel;
    // ShellCore decodes and validates the whole description (src/command_menu.rs).
    static Model Read(Object const& snapshot) {
        return Model::Read(snapshot, L"tabGroupsMenu", SHELL_COMMAND_MENU_KIND_TAB_GROUPS);
    }
    bool Resolve(Model const& model) {
        auto const& view = model.View();
        if (!view.has_session) return false;
        auto ids = model.Actions();
        auto const& fingerprint = model.fingerprint;
        bool changed{};
        winrt::check_hresult(shell_core_tab_groups_menu_resolve(core, view.session, view.revision, ids.data(),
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
        if (core) shell_core_tab_groups_menu_dismiss(core);
        for (auto context : contexts) context.Hide();
        contexts.clear();
        if (flyout) flyout.Hide();
        flyout = nullptr;
        anchor = nullptr;
    }
    void Open(Button const& button) {
        if (!enabled || !core || !dispatch) return;
        if (opening) {
            dispatch((L"tab-groups-menu:dismiss:" + std::to_wstring(opening)).c_str(), 0, anchor);
            Close();
            return;
        }
        uint32_t session{};
        if (shell_core_tab_groups_menu_open(core, &session) != SHELL_STATUS_OK || !session) return;
        opening = session;
        anchor = button;
        openingLifetime = std::make_shared<int>(0);
        dispatch((L"tab-groups-menu:open:" + std::to_wstring(session)).c_str(), 0, button);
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
        winrt::check_hresult(shell_core_tab_groups_menu_accept(core, session, revision, ids.data(), ids.size(),
                                                               reinterpret_cast<uint16_t const*>(fingerprint.c_str()),
                                                               fingerprint.size(), &changed) == SHELL_STATUS_OK
                                 ? S_OK
                                 : E_INVALIDARG);
        if (!changed || flyout) return;
        const auto alive = std::weak_ptr<int>(lifetime), current = std::weak_ptr<int>(openingLifetime);
        auto invoke = [this, session, revision, alive, current](uint32_t id) {
            if (alive.expired() || current.expired() || opening != session) return;
            bool accepted{};
            if (shell_core_tab_groups_menu_activate(core, session, revision, id, &accepted) != SHELL_STATUS_OK ||
                !accepted)
                return;
            auto command = L"tab-groups-menu:invoke:" + std::to_wstring(session) + L":" + std::to_wstring(revision) +
                           L":" + std::to_wstring(id);
            afterClose = [this, command, source = anchor, alive, current] {
                if (!alive.expired() && !current.expired() && enabled && dispatch) dispatch(command.c_str(), 0, source);
            };
            for (auto context : contexts) context.Hide();
            flyout.Hide();
        };
        flyout = Flyout();
        flyout.ShouldConstrainToRootBounds(false);
        flyout.Placement(anchor.FlowDirection() == FlowDirection::RightToLeft
                             ? Primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft
                             : Primitives::FlyoutPlacementMode::BottomEdgeAlignedRight);
        StackPanel content;
        content.Width(320);
        content.Spacing(4);
        Automation::AutomationProperties::SetAutomationId(content, L"FennTabGroupsMenu");
        auto text = [&](winrt::hstring const& value, bool heading) {
            TextBlock block;
            block.Text(value);
            block.TextWrapping(TextWrapping::Wrap);
            if (heading) {
                block.FontSize(18);
                block.FontWeight({600});
            }
            content.Children().Append(block);
        };
        text(model.Label(), true);
        if (view.empty_title_len) {
            text(model.EmptyTitle(), false);
            text(model.EmptyDescription(), false);
        }
        auto input = [this, alive](UIElement const& element) {
            element.AddHandler(UIElement::PointerPressedEvent(),
                               winrt::box_value(Microsoft::UI::Xaml::Input::PointerEventHandler(
                                   [this, alive](auto const&, auto const&) {
                                       if (!alive.expired()) keyboardActivation = false;
                                   })),
                               true);
            element.PreviewKeyDown([this, alive](auto const&, auto const&) {
                if (!alive.expired()) keyboardActivation = true;
            });
        };
        auto makeButton = [&](ShellCommandMenuItem const& entry) {
            auto button =
                Markup::XamlReader::Load(
                    LR"(<Button xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Style="{StaticResource SubtleButtonStyle}" HorizontalAlignment="Stretch" HorizontalContentAlignment="Left"/>)")
                    .as<Controls::Button>();
            TextBlock label;
            label.Text(Model::Label(entry));
            label.TextWrapping(TextWrapping::Wrap);
            button.Content(label);
            button.IsEnabled(entry.enabled);
            Automation::AutomationProperties::SetName(button, Model::Label(entry));
            Automation::AutomationProperties::SetAutomationId(button, L"FennTabGroupsMenu-" + Model::Key(entry));
            input(button);
            button.Click([invoke, id = entry.id](auto const&, auto const&) { invoke(id); });
            content.Children().Append(button);
            return button;
        };
        Controls::Button create{nullptr};
        MenuFlyout menu{nullptr};
        for (auto const& entry : model) {
            switch (entry.role) {
                case SHELL_COMMAND_MENU_ROLE_CREATE:
                    create = makeButton(entry);
                    break;
                case SHELL_COMMAND_MENU_ROLE_GROUP: {
                    auto button = makeButton(entry);
                    menu = MenuFlyout();
                    button.ContextFlyout(menu);
                    contexts.push_back(menu);
                    break;
                }
                case SHELL_COMMAND_MENU_ROLE_CONTEXT: {
                    if (!menu) break;  // ShellCore orders context rows after their group.
                    MenuFlyoutItem item;
                    item.Text(Model::Label(entry));
                    item.IsEnabled(entry.enabled);
                    Automation::AutomationProperties::SetAutomationId(item, L"FennTabGroupsMenu-" + Model::Key(entry));
                    input(item);
                    item.Click([invoke, id = entry.id](auto const&, auto const&) { invoke(id); });
                    menu.Items().Append(item);
                    break;
                }
                case SHELL_COMMAND_MENU_ROLE_MORE:
                    makeButton(entry);
                    break;
                default:
                    break;
            }
        }
        ScrollViewer scroll;
        scroll.MaxHeight(520);
        scroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
        scroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
        scroll.Content(content);
        flyout.Content(scroll);
        flyout.Opened([create, alive, current](auto const&, auto const&) {
            if (!alive.expired() && !current.expired() && create) create.Focus(FocusState::Programmatic);
        });
        flyout.Closed([this, session, alive](auto const&, auto const&) {
            if (alive.expired() || opening != session) return;
            auto send = std::move(afterClose);
            afterClose = {};
            opening = 0;
            shell_core_tab_groups_menu_dismiss(core);
            if (send)
                anchor.DispatcherQueue().TryEnqueue(std::move(send));
            else if (dispatch)
                dispatch((L"tab-groups-menu:dismiss:" + std::to_wstring(session)).c_str(), 0, anchor);
            contexts.clear();
            flyout = nullptr;
            anchor = nullptr;
        });
        flyout.ShowAt(anchor);
    }
};
