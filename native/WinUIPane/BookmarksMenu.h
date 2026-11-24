#pragma once

// WinUI owns menu navigation and popup lifetime. Commands carry the Firefox
// opening token and item ID, including when an old flyout finishes closing.
struct NativeBookmarksMenu {
    using Object = winrt::Windows::Data::Json::JsonObject;
    using Array = winrt::Windows::Data::Json::JsonArray;
    using Button = Microsoft::UI::Xaml::Controls::Button;
    using Flyout = Microsoft::UI::Xaml::Controls::MenuFlyout;
    using Element = Microsoft::UI::Xaml::FrameworkElement;
    using Rect = winrt::Windows::Foundation::Rect;
    using Items = winrt::Windows::Foundation::Collections::IVector<Microsoft::UI::Xaml::Controls::MenuFlyoutItemBase>;
    std::function<void(wchar_t const*, uint32_t, Element const&, Rect)> dispatch;
    Flyout flyout{nullptr};
    Button anchor{nullptr};
    winrt::hstring token, dismissed, structure;
    std::map<winrt::hstring, Microsoft::UI::Xaml::Controls::MenuFlyoutItem> leaves;
    winrt::hstring artwork;
    std::shared_ptr<int> lifetime = std::make_shared<int>(0);

    ~NativeBookmarksMenu() {
        lifetime.reset();
        Close();
    }
    void Close() {
        auto old = std::exchange(flyout, nullptr);
        anchor = nullptr;
        token.clear();
        leaves.clear();
        artwork.clear();
        if (old) old.Hide();
    }
    void Send(std::wstring_view verb, winrt::hstring const& id, uint32_t modifiers, Element const& source,
              Rect bounds) {
        if (!dispatch || !source.XamlRoot()) return;
        std::wstring command = L"bookmarks-toolbar:menu-";
        command.append(verb).append(L":").append(token.c_str()).append(L":").append(id.c_str());
        dispatch(command.c_str(), modifiers, source, bounds);
    }
    void Populate(Items const& items, Array const& rows, unsigned depth, unsigned& count) {
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        if (depth > 8 || rows.Size() > 192 - count) winrt::throw_hresult(E_INVALIDARG);
        count += rows.Size();
        auto alive = std::weak_ptr<int>(lifetime);
        for (auto value : rows) {
            auto row = value.GetObject();
            auto kind = row.GetNamedString(L"kind");
            if (kind == L"separator") {
                items.Append(MenuFlyoutSeparator());
                continue;
            }
            auto id = row.GetNamedString(L"id"), label = row.GetNamedString(L"label");
            NativeJson::RequireLength(id, 16);
            NativeJson::RequireLength(label, 1024);
            const bool enabled = !row.GetNamedBoolean(L"disabled", false);
            MenuFlyoutItemBase item{nullptr};
            if (kind == L"folder") {
                MenuFlyoutSubItem sub;
                sub.Text(label);
                sub.Icon(SymbolIcon(Symbol::Folder));
                Populate(sub.Items(), row.GetNamedArray(L"children"), depth + 1, count);
                item = sub;
            } else if (kind == L"item") {
                MenuFlyoutItem leaf;
                leaf.Text(label);
                leaf.Click([this, alive, opening = token, id](auto const&, auto const&) {
                    if (!alive.expired() && token == opening && anchor) Send(L"pick", id, KeyModifiers(), anchor, {});
                });
                leaves.emplace(id, leaf);
                item = leaf;
            } else
                winrt::throw_hresult(E_INVALIDARG);
            item.IsEnabled(enabled);
            Automation::AutomationProperties::SetAutomationId(item, L"FennBookmarkMenuItem-" + id);
            item.ContextRequested([this, alive, opening = token, id](auto const& sender, auto const& e) {
                if (alive.expired() || token != opening || !anchor) return;
                auto element = sender.template as<Element>();
                winrt::Windows::Foundation::Point p{};
                e.TryGetPosition(element, p);
                e.Handled(true);
                Send(L"context", id, 0, element, {p.X, p.Y, 1, 1});
                flyout.Hide();
            });
            item.AddHandler(
                UIElement::PointerReleasedEvent(),
                winrt::box_value(Microsoft::UI::Xaml::Input::PointerEventHandler(
                    [this, alive, opening = token, id, folder = kind == L"folder"](auto const& sender, auto const& e) {
                        if (alive.expired() || opening != token || !anchor) return;
                        auto release =
                            e.GetCurrentPoint(sender.template as<Element>()).Properties().PointerUpdateKind();
                        auto modifiers = uint32_t(e.KeyModifiers()) & 15u;
                        bool middle = release == Microsoft::UI::Input::PointerUpdateKind::MiddleButtonReleased;
                        bool modifiedFolder = folder && (modifiers & 5u) &&
                                              release == Microsoft::UI::Input::PointerUpdateKind::LeftButtonReleased;
                        if (!middle && !modifiedFolder) return;
                        e.Handled(true);
                        Send(middle ? L"middle" : L"pick", id, modifiers, anchor, {});
                        flyout.Hide();
                    })),
                true);
            items.Append(item);
        }
    }
    static uint32_t KeyModifiers() {
        return (GetKeyState(VK_CONTROL) < 0 ? 1u : 0u) | (GetKeyState(VK_MENU) < 0 ? 2u : 0u) |
               (GetKeyState(VK_SHIFT) < 0 ? 4u : 0u);
    }
    void Apply(Object const& model, std::vector<Button> const& buttons, Element const& row) {
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        auto next = model.GetNamedString(L"token", L"");
        if (next.empty() || next == dismissed) {
            Close();
            return;
        }
        auto id = model.GetNamedString(L"anchor");
        auto found = std::find_if(buttons.begin(), buttons.end(),
                                  [&](auto const& b) { return winrt::unbox_value<winrt::hstring>(b.Tag()) == id; });
        if (found == buttons.end() || !found->XamlRoot()) {
            Close();
            return;
        }
        auto rows = model.GetNamedArray(L"rows");
        auto signature = rows.Stringify();
        if (next != token || anchor != *found || signature != structure) {
            Close();
            anchor = *found;
            token = next;
            structure = signature;
            flyout = Flyout();
            Automation::AutomationProperties::SetName(flyout, Automation::AutomationProperties::GetName(anchor));
            flyout.ShouldConstrainToRootBounds(false);
            flyout.Placement(anchor.FlowDirection() == FlowDirection::RightToLeft
                                 ? Primitives::FlyoutPlacementMode::BottomEdgeAlignedRight
                                 : Primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft);
            flyout.OverlayInputPassThroughElement(row);
            unsigned count = 0;
            Populate(flyout.Items(), rows, 0, count);
            flyout.Closed([this, alive = std::weak_ptr<int>(lifetime)](auto const& sender, auto const&) {
                if (alive.expired() || sender != flyout) return;
                dismissed = token;
                Send(L"closed", L"0", 0, anchor, {});
                Close();
            });
            Microsoft::UI::Input::InputFocusController::GetForIsland(anchor.XamlRoot().ContentIsland()).TrySetFocus();
            anchor.Focus(FocusState::Programmatic);
            flyout.ShowAt(anchor);
        }
        auto images = model.GetNamedObject(L"images", Object());
        auto fingerprint = images.Stringify();
        if (artwork == fingerprint) return;
        size_t pixels = 0;
        for (auto const& [key, leaf] : leaves) {
            if (!images.HasKey(key)) {
                leaf.Icon(nullptr);
                continue;
            }
            auto image = images.GetNamedObject(key).GetNamedObject(L"image");
            NativeJson::ValidateImage(image, pixels, {16, 32768});
            ImageIcon icon;
            icon.Source(NativeJson::DecodeImage(image));
            leaf.Icon(icon);
        }
        artwork = fingerprint;
    }
};
