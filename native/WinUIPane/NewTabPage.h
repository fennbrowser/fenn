#pragma once
#include "JsonValidation.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <winrt/Microsoft.UI.Composition.h>
#include <winrt/Microsoft.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.ViewManagement.h>

// Window-local WinUI presentation only. The address editor is a sibling with a
// permanent parent; Firefox supplies eligibility, labels and opaque actions.
struct NativeNewTabPage {
    using Object = winrt::Windows::Data::Json::JsonObject;
    // The time-of-day greeting (Firefox's localized labels, chosen here so the
    // startup cache greets correctly before Firefox connects).
    Microsoft::UI::Xaml::Controls::TextBlock heading{nullptr};
    Microsoft::UI::Xaml::Controls::TextBlock subline{nullptr};
    // Shortcuts: a plain section title with an Edit button, over a grid of
    // individual tile buttons (each tile is its own surface; no outer card).
    Microsoft::UI::Xaml::Controls::StackPanel shortcutsSection{nullptr};
    Microsoft::UI::Xaml::Controls::TextBlock shortcutsHeader{nullptr};
    Microsoft::UI::Xaml::Controls::Button shortcutsEdit{nullptr};
    Microsoft::UI::Xaml::Controls::TextBlock shortcutsEditLabel{nullptr};
    Microsoft::UI::Xaml::Controls::FontIcon shortcutsEditGlyph{nullptr};
    // Each child is a tile cell (a Grid tagged with the shortcut ID holding the
    // tile button and its edit-mode options badge), then the Add tile while
    // editing.
    Microsoft::UI::Xaml::Controls::Grid shortcuts{nullptr};
    // Shortcut editing. Firefox owns top-sites semantics and publishes the
    // labels (`shortcutEditor`) only when its top-sites feed can take edits;
    // edit mode itself is presentation and stays native.
    Object editor{nullptr};
    bool editing{};
    Microsoft::UI::Xaml::Controls::Button addTile{nullptr};
    Microsoft::UI::Xaml::Controls::MenuFlyout tileMenu{nullptr};
    Microsoft::UI::Xaml::Controls::MenuFlyoutItem menuPin{nullptr}, menuUnpin{nullptr}, menuEdit{nullptr},
        menuDismiss{nullptr};
    winrt::hstring menuId;
    Microsoft::UI::Xaml::FrameworkElement menuAnchor{nullptr};
    // One activation per menu opening; the action runs after the menu closes.
    std::shared_ptr<bool> menuFired = std::make_shared<bool>(true);
    std::function<void()> afterMenu;
    Microsoft::UI::Xaml::Controls::Flyout editFlyout{nullptr};
    Microsoft::UI::Xaml::Controls::TextBlock editHeader{nullptr}, editError{nullptr};
    Microsoft::UI::Xaml::Controls::TextBox editTitle{nullptr}, editUrl{nullptr};
    Microsoft::UI::Xaml::Controls::Button editSave{nullptr}, editCancel{nullptr};
    winrt::hstring editId;
    // Edit mode's jiggle: one running rotation per tile cell.
    std::vector<std::pair<Microsoft::UI::Xaml::UIElement, Microsoft::UI::Composition::CompositionAnimation>> jiggles;
    // Sends {op, id, url, label}; the host adds the session and command.
    std::function<void(Object const&)> editShortcut;
    static constexpr const wchar_t* kEditorLabels[] = {
        L"add",   L"addName",          L"pin", L"unpin",          L"edit",    L"dismiss", L"addHeader", L"editHeader",
        L"title", L"titlePlaceholder", L"url", L"urlPlaceholder", L"invalid", L"save",    L"create",    L"cancel"};
    // Edit mode's Done label: Firefox publishes it only live, so the cached
    // startup page never edits. Shortcut affordances also need `editor`.
    winrt::hstring editDone;
    bool CanEdit() const { return enabled && !editDone.empty(); }
    // Hides (true) or shows a Home card; the host adds the session and command.
    std::function<void(winrt::hstring const&, bool)> editCard;
    uint32_t cardCount{};
    Microsoft::UI::Xaml::Controls::ScrollViewer shortcutsScroll{nullptr};
    // Shortcuts, then the Recent and Saved cards, in the area below the editor;
    // it scrolls when the window is too short for the whole Home group.
    Microsoft::UI::Xaml::Controls::StackPanel body{nullptr};
    // Home's group, top to bottom: greeting, subline, the editor (its top is
    // kHeroAbove below the greeting's), then kContentGap, then the body.
    // The greeting's top is kTopGap below the toolbar (Home is top-aligned).
    static constexpr double kTopGap = 40;
    // The content column's widest: one row of eight 96-DIP tiles with their
    // 8-DIP gaps, as wide as Start's pinned row (owner, 2026-11-21: 1000 DIP
    // made Home too wide).
    static constexpr double kMaxColumn = 8 * 96 + 7 * 8;
    static constexpr double kHeroAbove = 84;
    static constexpr double kSublineAbove = 44;
    static constexpr double kContentGap = 48;
    // Home's Recent and Saved cards, in Firefox's order. Rows are opaque IDs.
    struct Card {
        // The card and, as a sibling, its edit-mode hide/show button.
        Microsoft::UI::Xaml::Controls::Grid cell{nullptr};
        Microsoft::UI::Xaml::Controls::Button badge{nullptr};
        Microsoft::UI::Xaml::Controls::FontIcon badgeGlyph{nullptr}, chevron{nullptr};
        winrt::hstring id, hide, show;
        bool hidden{}, shown{};
        // Empty (no rows, loaded): shown as a one-line hint, not a card.
        bool empty{}, compact{};
        double reserve{kCardRows * (kCardRowHeight + 2)};
        Microsoft::UI::Xaml::Controls::Border border{nullptr};
        Microsoft::UI::Xaml::Controls::Button header{nullptr};
        Microsoft::UI::Xaml::Controls::TextBlock title{nullptr};
        Microsoft::UI::Xaml::Controls::Grid area{nullptr};
        Microsoft::UI::Xaml::Controls::StackPanel rows{nullptr};
        Microsoft::UI::Xaml::Controls::StackPanel emptyPanel{nullptr};
        Microsoft::UI::Xaml::Controls::FontIcon emptyIcon{nullptr};
        Microsoft::UI::Xaml::Controls::TextBlock emptyTitle{nullptr}, emptyHint{nullptr};
        winrt::hstring menu, more;
        std::vector<winrt::hstring> ids;
    };
    static constexpr uint32_t kCardRows = 5;
    static constexpr double kCardRowHeight = 56;
    // Recent's leading rows with a page preview image (at most two).
    static constexpr double kPreviewRowHeight = 124;
    // Images Firefox sends once each over the publish-only homeImages channel,
    // decoded once, by opaque ID; snapshots carry only the IDs. A missing ID
    // (a restarted shell, or eviction) is asked for again, once.
    std::map<winrt::hstring, Microsoft::UI::Xaml::Media::Imaging::WriteableBitmap> imageCache;
    std::deque<winrt::hstring> imageOrder;
    std::set<winrt::hstring> imageRequested;
    std::vector<winrt::hstring> imageMissing;
    std::map<winrt::hstring,
             std::vector<std::function<void(Microsoft::UI::Xaml::Media::Imaging::WriteableBitmap const&)>>>
        imageWaiters;
    std::function<void(std::vector<winrt::hstring> const&)> requestImages;
    static constexpr size_t kImageCache = 64;
    Microsoft::UI::Xaml::Controls::Grid cards{nullptr};
    Card cardViews[2];
    std::shared_ptr<int> lifetime = std::make_shared<int>(0);
    std::function<void(winrt::hstring const&)> activate;
    // The geometry Arrange last applied, so a layout pass that changes nothing
    // writes no properties (Arrange runs from LayoutUpdated).
    struct Placement {
        double height{-1}, editorTop{-1}, editorHeight{-1}, left{-1}, width{-1};
        bool operator==(Placement const& other) const {
            return height == other.height && editorTop == other.editorTop && editorHeight == other.editorHeight &&
                   left == other.left && width == other.width;
        }
    } placed;
    // Opens the product menu's History or Bookmarks section at a card title;
    // false when that menu is unavailable, so the title opens Firefox's Library.
    std::function<bool(Microsoft::UI::Xaml::Controls::Button const&, winrt::hstring const&)> openMenu;
    bool enabled{};
    Object state;
    // Home's arrival light: a comet in the user's accent colour rises behind
    // the page to the field, whose rim then glows, and fades (3.6 s). Its
    // visuals and lights exist only while it plays, in a layer behind the
    // field.
    Microsoft::UI::Xaml::Controls::Canvas glowHost{nullptr};
    Microsoft::UI::Composition::ContainerVisual glow{nullptr};
    // The light's field-relative part, moved with the field while it plays.
    Microsoft::UI::Composition::ContainerVisual glowTrack{nullptr};
    // The visible field's bounds in the address layer (the editor's box is
    // taller than the field drawn in it); false before it is laid out.
    std::function<bool(winrt::Windows::Foundation::Rect&)> fieldBounds;
    // The field's corner radius on Home, which the light's path follows.
    float fieldCorner = 4;
    // The light's pools on the page, moved with the field like glowTrack.
    Microsoft::UI::Composition::ContainerVisual glowWash{nullptr};
    bool arrivalPending{};
    // fenn.winui.newtab.arrivalComet: the comet strikes the field before its
    // glow (owner, 2026-11-22: kept, off by default, to compare without it).
    bool arrivalComet{};
    double lastArrival{};
    ~NativeNewTabPage() { lifetime.reset(); }

    static constexpr const wchar_t* kGreetings[] = {L"morning", L"afternoon", L"evening"};
    static const wchar_t* GreetingKey() {
        SYSTEMTIME now{};
        GetLocalTime(&now);
        return now.wHour >= 5 && now.wHour < 12    ? L"morning"
               : now.wHour >= 12 && now.wHour < 18 ? L"afternoon"
                                                   : L"evening";
    }
    static bool ImageId(winrt::hstring const& id) {
        return id.size() >= 2 && id.size() <= 13 && id[0] == L'i' &&
               std::all_of(id.begin() + 1, id.end(),
                           [](wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z'); });
    }
    static void CheckImageId(Object const& item, const wchar_t* key) {
        if (item.HasKey(key) && !ImageId(item.GetNamedString(key))) winrt::throw_hresult(E_INVALIDARG);
    }
    static Object Read(Object const& snapshot) {
        auto value = snapshot.GetNamedObject(L"newTab", Object());
        value.GetNamedBoolean(L"animate", false);
        value.GetNamedBoolean(L"arrivalComet", false);
        if (const double arrival = value.GetNamedNumber(L"arrival", 0);
            arrival < 0 || arrival > 4294967295.0 || arrival != std::floor(arrival))
            winrt::throw_hresult(E_INVALIDARG);
        if (!value.GetNamedBoolean(L"enabled", false)) return value;
        NativeJson::RequireLength(value.GetNamedString(L"name"), 128);
        NativeJson::RequireLength(value.GetNamedString(L"shortcutsLabel"), 512);
        if (value.HasKey(L"greetings") &&
            value.GetNamedValue(L"greetings").ValueType() != winrt::Windows::Data::Json::JsonValueType::Null) {
            auto greetings = value.GetNamedObject(L"greetings");
            for (auto key : kGreetings) NativeJson::RequireLength(greetings.GetNamedString(key), 256);
        }
        NativeJson::RequireLength(value.GetNamedString(L"subline", L""), 256);
        NativeJson::RequireLength(value.GetNamedString(L"shortcutsEdit", L""), 128);
        NativeJson::RequireLength(value.GetNamedString(L"editDone", L""), 128);
        if (value.HasKey(L"shortcutEditor") &&
            value.GetNamedValue(L"shortcutEditor").ValueType() != winrt::Windows::Data::Json::JsonValueType::Null) {
            auto labels = value.GetNamedObject(L"shortcutEditor");
            for (auto key : kEditorLabels)
                if (labels.GetNamedString(key).empty() || labels.GetNamedString(key).size() > 256)
                    winrt::throw_hresult(E_INVALIDARG);
        }
        auto rows = value.GetNamedArray(L"shortcuts");
        if (rows.Size() > 8) winrt::throw_hresult(E_INVALIDARG);
        size_t pixels{};
        NativeJson::ValidateImage(value, pixels, {128, 49152});
        std::set<winrt::hstring> ids;
        for (auto row : rows) {
            auto item = row.GetObject();
            auto id = item.GetNamedString(L"id");
            if (id.empty() || id.size() > 64 || !ids.insert(id).second) winrt::throw_hresult(E_INVALIDARG);
            NativeJson::RequireLength(item.GetNamedString(L"label"), 256);
            NativeJson::ValidateImage(item, pixels, {48, 49152});
            CheckImageId(item, L"imageId");
            item.GetNamedBoolean(L"pinned", false);
            NativeJson::RequireLength(item.GetNamedString(L"options", L""), 512);
            if (item.HasKey(L"edit")) {
                auto edit = item.GetNamedObject(L"edit");
                NativeJson::RequireLength(edit.GetNamedString(L"url"), 2048);
                NativeJson::RequireLength(edit.GetNamedString(L"label"), 256);
            }
        }
        if (value.HasKey(L"lists")) ReadLists(value.GetNamedArray(L"lists"), pixels);
        return value;
    }
    static void ReadLists(winrt::Windows::Data::Json::JsonArray const& lists, size_t& pixels) {
        if (lists.Size() > 2) winrt::throw_hresult(E_INVALIDARG);
        std::set<winrt::hstring> listIds, rowIds;
        for (auto value : lists) {
            auto list = value.GetObject();
            const auto id = list.GetNamedString(L"id");
            if ((id != L"recent" && id != L"saved") || !listIds.insert(id).second) winrt::throw_hresult(E_INVALIDARG);
            NativeJson::RequireLength(list.GetNamedString(L"label"), 256);
            NativeJson::RequireLength(list.GetNamedString(L"menu"), 32);
            NativeJson::RequireLength(list.GetNamedString(L"more"), 64);
            NativeJson::RequireLength(list.GetNamedString(L"moreLabel"), 256);
            NativeJson::RequireLength(list.GetNamedString(L"empty"), 256);
            NativeJson::RequireLength(list.GetNamedString(L"emptyTitle", L""), 256);
            list.GetNamedBoolean(L"hidden", false);
            NativeJson::RequireLength(list.GetNamedString(L"hide", L""), 256);
            NativeJson::RequireLength(list.GetNamedString(L"show", L""), 256);
            list.GetNamedBoolean(L"loading", false);
            auto rows = list.GetNamedArray(L"rows");
            if (rows.Size() > kCardRows) winrt::throw_hresult(E_INVALIDARG);
            for (auto row : rows) {
                auto item = row.GetObject();
                const auto rowId = item.GetNamedString(L"id");
                if (rowId.empty() || rowId.size() > 64 || !rowIds.insert(rowId).second)
                    winrt::throw_hresult(E_INVALIDARG);
                NativeJson::RequireLength(item.GetNamedString(L"label"), 256);
                NativeJson::RequireLength(item.GetNamedString(L"detail"), 256);
                NativeJson::RequireLength(item.GetNamedString(L"caption"), 128);
                NativeJson::ValidateImage(item, pixels, {32, 49152});
                CheckImageId(item, L"imageId");
                CheckImageId(item, L"previewId");
                item.GetNamedBoolean(L"preview", false);
            }
        }
    }
    // Before Firefox connects: this launch's offer, and Firefox's profile cache
    // (fenn-startup-newtab.json) for the artwork and opaque shortcut IDs. A routed
    // offer carries live localized labels; the early native hook's offer has only
    // the locale, so the cache's labels apply when written for that locale. A
    // missing or invalid cache presents no shortcuts.
    static Object ReadStartup(const wchar_t* profile, Object const& offer, winrt::hstring const& locale) {
        using winrt::Windows::Data::Json::JsonArray;
        using winrt::Windows::Data::Json::JsonValue;
        const bool liveLabels = offer.HasKey(L"name");
        Object value;
        value.Insert(L"enabled", JsonValue::CreateBooleanValue(true));
        value.Insert(L"name", JsonValue::CreateStringValue(offer.GetNamedString(L"name", L"")));
        value.Insert(L"shortcutsLabel", JsonValue::CreateStringValue(offer.GetNamedString(L"shortcutsLabel", L"")));
        value.Insert(L"shortcuts", JsonArray());
        if (liveLabels)
            for (auto key : {L"greetings", L"subline", L"shortcutsEdit"})
                if (offer.HasKey(key)) value.Insert(key, offer.GetNamedValue(key));
        Object wrapper;
        wrapper.Insert(L"newTab", value);
        Read(wrapper);
        try {
            if (!profile || !*profile) return value;
            const auto path = std::wstring(profile) + L"\\fenn-startup-newtab.json";
            HANDLE file =
                CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) return value;
            struct Close {
                HANDLE value;
                ~Close() { CloseHandle(value); }
            } close{file};
            LARGE_INTEGER size{};
            if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 524288) return value;
            std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
            DWORD read{};
            if (!ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) || read != bytes.size())
                return value;
            auto cached = Object::Parse(winrt::to_hstring(bytes));
            if (cached.GetNamedNumber(L"version") != 1) return value;
            Object candidate = Object::Parse(value.Stringify());
            if (!liveLabels && !locale.empty() && cached.GetNamedString(L"locale", L"") == locale) {
                for (auto key : {L"name", L"shortcutsLabel"})
                    candidate.Insert(key, JsonValue::CreateStringValue(cached.GetNamedString(key, L"")));
                for (auto key : {L"greetings", L"subline", L"shortcutsEdit"})
                    if (cached.HasKey(key)) candidate.Insert(key, cached.GetNamedValue(key));
                if (cached.HasKey(L"lists")) candidate.Insert(L"lists", cached.GetNamedValue(L"lists"));
            }
            candidate.Insert(L"shortcuts", cached.GetNamedArray(L"shortcuts"));
            Object check;
            check.Insert(L"newTab", candidate);
            Read(check);
            for (auto row : candidate.GetNamedArray(L"shortcuts")) {
                const auto id = row.GetObject().GetNamedString(L"id");
                if (!std::all_of(id.begin(), id.end(),
                                 [](wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z'); }))
                    return value;
            }
            // The default page's tab face and empty-field address, localized:
            // only for this locale. Either part is dropped if invalid.
            if (!locale.empty() && cached.GetNamedString(L"locale", L"") == locale) {
                try {
                    auto tab = cached.GetNamedObject(L"tab");
                    const auto title = tab.GetNamedString(L"title");
                    size_t pixels{};
                    NativeJson::ValidateImage(tab, pixels, {32, 1024});
                    if (!title.empty() && title.size() <= 1024 && tab.HasKey(L"image"))
                        candidate.Insert(L"startupTab", tab);
                } catch (...) {}
                try {
                    auto address = cached.GetNamedObject(L"address");
                    const auto placeholder = address.GetNamedString(L"placeholder");
                    if (placeholder.size() > 1024) winrt::throw_hresult(E_INVALIDARG);
                    if (address.HasKey(L"mode") &&
                        address.GetNamedValue(L"mode").ValueType() != winrt::Windows::Data::Json::JsonValueType::Null) {
                        auto mode = address.GetNamedObject(L"mode");
                        size_t pixels{};
                        NativeJson::ValidateImage(mode, pixels, {64, 4096});
                        if (!mode.HasKey(L"image") || mode.GetNamedString(L"label", L"").size() > 1024)
                            winrt::throw_hresult(E_INVALIDARG);
                    }
                    candidate.Insert(L"startupAddress", address);
                } catch (...) {}
            }
            return candidate;
        } catch (...) {
            return value;
        }
    }
    template <typename T>
    static T Load(const wchar_t* xaml) {
        return Microsoft::UI::Xaml::Markup::XamlReader::Load(xaml).as<T>();
    }
    void Create(Microsoft::UI::Xaml::Controls::Canvas const& canvas) {
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        // First in the layer, so below the editor (inserted after Create).
        glowHost = Canvas();
        glowHost.IsHitTestVisible(false);
        canvas.Children().Append(glowHost);
        heading = Load<TextBlock>(
            LR"(<TextBlock xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Style="{StaticResource TitleTextBlockStyle}" TextTrimming="CharacterEllipsis"/>)");
        Automation::AutomationProperties::SetHeadingLevel(heading, Automation::Peers::AutomationHeadingLevel::Level1);
        subline = Load<TextBlock>(
            LR"(<TextBlock xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Style="{StaticResource BodyTextBlockStyle}" Foreground="{ThemeResource TextFillColorSecondaryBrush}" TextTrimming="CharacterEllipsis" TextWrapping="NoWrap"/>)");
        shortcutsSection = Load<StackPanel>(
            LR"(<StackPanel xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Spacing="8">
              <Grid>
                <TextBlock Style="{StaticResource BodyStrongTextBlockStyle}" VerticalAlignment="Center" TextTrimming="CharacterEllipsis" Margin="17,0,0,0"/>
                <Button Style="{StaticResource SubtleButtonStyle}" HorizontalAlignment="Right" Padding="8,4,8,4" Margin="0,0,9,0">
                  <StackPanel Orientation="Horizontal" Spacing="6">
                    <FontIcon Glyph="&#xE70F;" FontSize="12" VerticalAlignment="Center"/>
                    <TextBlock Style="{StaticResource CaptionTextBlockStyle}" VerticalAlignment="Center"/>
                  </StackPanel>
                </Button>
              </Grid>
            </StackPanel>)");
        // Like Start's "Pinned" (owner, 2026-11-21), the title is indented to
        // the content line the cards' titles use (1 + 8 + 8 DIP in); the tiles'
        // hover surfaces reach out past it. Edit keeps the same inset on the
        // right, its label 17 DIP in like the cards' chevrons.
        auto shortcutsTitleRow = shortcutsSection.Children().GetAt(0).as<Grid>();
        shortcutsHeader = shortcutsTitleRow.Children().GetAt(0).as<TextBlock>();
        shortcutsEdit = shortcutsTitleRow.Children().GetAt(1).as<Button>();
        shortcutsEditGlyph = shortcutsEdit.Content().as<StackPanel>().Children().GetAt(0).as<FontIcon>();
        shortcutsEditLabel = shortcutsEdit.Content().as<StackPanel>().Children().GetAt(1).as<TextBlock>();
        Automation::AutomationProperties::SetHeadingLevel(shortcutsHeader,
                                                          Automation::Peers::AutomationHeadingLevel::Level2);
        Automation::AutomationProperties::SetAutomationId(shortcutsEdit, L"FennNewTabShortcutsEdit");
        shortcutsEdit.Click([this, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const&) {
            if (!alive.expired()) SetEditing(!editing);
        });
        shortcuts = Grid();
        shortcuts.ColumnSpacing(8);
        shortcuts.RowSpacing(8);
        shortcutsSection.Children().Append(shortcuts);
        cards = Grid();
        cards.Margin({0, 24, 0, 0});
        cards.ColumnSpacing(16);
        cards.RowSpacing(16);
        for (auto& card : cardViews) CreateCard(card);
        body = StackPanel();
        // Its desired height is the block's height; top-aligned so the
        // arranged height never grows to the viewport's.
        body.VerticalAlignment(VerticalAlignment::Top);
        body.Children().Append(shortcutsSection);
        body.Children().Append(cards);
        // Escape anywhere in Home's body leaves edit mode (its popups handle
        // their own Escape first).
        body.KeyDown([this, alive = std::weak_ptr<int>(lifetime)](
                         auto const&, Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& args) {
            if (alive.expired() || !editing || args.Key() != winrt::Windows::System::VirtualKey::Escape) return;
            args.Handled(true);
            SetEditing(false);
            shortcutsEdit.Focus(FocusState::Keyboard);
        });
        shortcutsScroll = ScrollViewer();
        shortcutsScroll.Content(body);
        shortcutsScroll.HorizontalScrollMode(ScrollMode::Disabled);
        shortcutsScroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
        shortcutsScroll.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);
        Automation::AutomationProperties::SetAutomationId(heading, L"FennNewTabHeading");
        Automation::AutomationProperties::SetAutomationId(subline, L"FennNewTabSubline");
        Automation::AutomationProperties::SetAutomationId(shortcutsHeader, L"FennNewTabShortcutsHeader");
        Automation::AutomationProperties::SetAutomationId(shortcuts, L"FennNewTabShortcuts");
        for (UIElement element :
             {UIElement(heading), UIElement(subline), UIElement(shortcutsSection), UIElement(cards)})
            Hosting::ElementCompositionPreview::SetIsTranslationEnabled(element, true);
        for (UIElement element : {UIElement(heading), UIElement(subline), UIElement(shortcutsScroll)}) {
            canvas.Children().Append(element);
            element.Visibility(Visibility::Collapsed);
        }
    }
    void CreateCard(Card& card) {
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        // A stock card surface (the Store's list cards use the same resources):
        // a full-width subtle title button with the chevron at its end, then up
        // to five rows, or a centred empty state.
        card.border = Load<Border>(
            LR"(<Border xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Background="{ThemeResource CardBackgroundFillColorDefaultBrush}" BorderBrush="{ThemeResource CardStrokeColorDefaultBrush}" BorderThickness="1" CornerRadius="{ThemeResource OverlayCornerRadius}" Padding="8,8,8,12">
              <StackPanel Spacing="4">
                <Button Style="{StaticResource SubtleButtonStyle}" Padding="8,6,8,6" HorizontalAlignment="Stretch" HorizontalContentAlignment="Stretch">
                  <Grid ColumnSpacing="8">
                    <Grid.ColumnDefinitions><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>
                    <TextBlock Style="{StaticResource BodyStrongTextBlockStyle}" TextTrimming="CharacterEllipsis" VerticalAlignment="Center"/>
                    <FontIcon Grid.Column="1" Glyph="&#xE76C;" FontSize="12" VerticalAlignment="Center"/>
                  </Grid>
                </Button>
                <Grid>
                  <StackPanel XYFocusKeyboardNavigation="Enabled" TabFocusNavigation="Once" Spacing="2"/>
                  <StackPanel HorizontalAlignment="Center" VerticalAlignment="Center" Spacing="4" MaxWidth="320" Visibility="Collapsed">
                    <FontIcon FontSize="24" Foreground="{ThemeResource TextFillColorSecondaryBrush}" Margin="0,0,0,4"/>
                    <TextBlock Style="{StaticResource BodyStrongTextBlockStyle}" TextAlignment="Center" TextWrapping="Wrap"/>
                    <TextBlock Style="{StaticResource CaptionTextBlockStyle}" Foreground="{ThemeResource TextFillColorSecondaryBrush}" TextAlignment="Center" TextWrapping="Wrap"/>
                  </StackPanel>
                </Grid>
              </StackPanel>
            </Border>)");
        auto content = card.border.Child().as<StackPanel>();
        card.header = content.Children().GetAt(0).as<Button>();
        card.title = card.header.Content().as<Grid>().Children().GetAt(0).as<TextBlock>();
        card.chevron = card.header.Content().as<Grid>().Children().GetAt(1).as<FontIcon>();
        card.area = content.Children().GetAt(1).as<Grid>();
        card.area.MinHeight(kCardRows * (kCardRowHeight + 2));
        card.rows = card.area.Children().GetAt(0).as<StackPanel>();
        card.emptyPanel = card.area.Children().GetAt(1).as<StackPanel>();
        card.emptyIcon = card.emptyPanel.Children().GetAt(0).as<FontIcon>();
        card.emptyTitle = card.emptyPanel.Children().GetAt(1).as<TextBlock>();
        card.emptyHint = card.emptyPanel.Children().GetAt(2).as<TextBlock>();
        Automation::AutomationProperties::SetHeadingLevel(card.header,
                                                          Automation::Peers::AutomationHeadingLevel::Level2);
        card.header.Click([this, &card, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const&) {
            if (alive.expired() || !enabled) return;
            if (!card.menu.empty() && openMenu && openMenu(card.header, card.menu)) return;
            if (!card.more.empty() && activate) activate(card.more);
        });
        card.cell = Grid();
        card.cell.Children().Append(card.border);
        // In edit mode it sits where the title's chevron was (the title does
        // not open its menu while editing).
        card.badge = Load<Button>(
            LR"(<Button xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Style="{StaticResource SubtleButtonStyle}" Width="32" Height="32" Padding="0" CornerRadius="16" HorizontalAlignment="Right" VerticalAlignment="Top" Margin="0,8,8,0" Visibility="Collapsed">
              <FontIcon FontSize="14"/>
            </Button>)");
        card.badgeGlyph = card.badge.Content().as<FontIcon>();
        card.badge.Click([this, &card, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const&) {
            if (!alive.expired() && editing && CanEdit() && editCard && !card.id.empty())
                editCard(card.id, !card.hidden);
        });
        card.cell.Children().Append(card.badge);
        Centre(card.cell);
        cards.Children().Append(card.cell);
    }
    void ApplyCard(Card& card, Object const& list) {
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        const auto id = list.GetNamedString(L"id");
        const auto label = list.GetNamedString(L"label");
        card.id = id;
        card.hidden = list.GetNamedBoolean(L"hidden", false);
        card.hide = list.GetNamedString(L"hide", L"");
        card.show = list.GetNamedString(L"show", L"");
        Automation::AutomationProperties::SetAutomationId(card.badge, L"FennHomeCardToggle-" + id);
        card.title.Text(label);
        Automation::AutomationProperties::SetName(card.header, label);
        Automation::AutomationProperties::SetAutomationId(card.header, L"FennHomeCardTitle-" + id);
        Automation::AutomationProperties::SetAutomationId(card.rows, L"FennHomeCard-" + id);
        Automation::AutomationProperties::SetAutomationId(card.area, L"FennHomeCardArea-" + id);
        Automation::AutomationProperties::SetName(card.area, label);
        Automation::AutomationProperties::SetName(card.rows, label);
        ToolTipService::SetToolTip(card.header, winrt::box_value(list.GetNamedString(L"moreLabel")));
        card.menu = list.GetNamedString(L"menu");
        card.more = list.GetNamedString(L"more");
        auto rows = list.GetNamedArray(L"rows");
        // A row's template follows its preview flag, so it is part of identity.
        std::vector<winrt::hstring> ids;
        uint32_t previews{};
        for (auto row : rows) {
            const bool preview = row.GetObject().GetNamedBoolean(L"preview", false);
            previews += preview;
            ids.push_back(row.GetObject().GetNamedString(L"id") + (preview ? L"+" : L""));
        }
        // While a list is still loading, its card keeps five rows of space so
        // the page does not jump; once loaded it is as tall as its rows
        // (owner, 2026-11-20: reserved empty rows looked unfinished).
        card.reserve =
            list.GetNamedBoolean(L"loading", false)
                ? (std::max)(kCardRows * (kCardRowHeight + 2),
                             previews * (kPreviewRowHeight + 2) + (kCardRows - previews) * (kCardRowHeight + 2))
                : 0.0;
        const bool sameRows = ids == card.ids;
        if (!sameRows) card.rows.Children().Clear();
        card.ids = ids;
        uint32_t index{};
        for (auto row : rows) {
            auto item = row.GetObject();
            const auto rowId = item.GetNamedString(L"id");
            const bool preview = item.GetNamedBoolean(L"preview", false);
            Button button{nullptr};
            if (sameRows) {
                button = card.rows.Children().GetAt(index++).as<Button>();
            } else if (preview) {
                // A wide media row: Firefox's saved page preview (16:9, its
                // own rounded frame) beside the title, site and time. Until
                // the image arrives, the favicon sits on the frame's fill.
                button = Load<Button>(
                    LR"(<Button xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Style="{StaticResource SubtleButtonStyle}" HorizontalAlignment="Stretch" HorizontalContentAlignment="Stretch" Padding="8" Height="124">
                      <Grid ColumnSpacing="16">
                        <Grid.ColumnDefinitions><ColumnDefinition Width="192"/><ColumnDefinition Width="*"/></Grid.ColumnDefinitions>
                        <Border Width="192" Height="108" CornerRadius="6" Background="{ThemeResource ControlFillColorSecondaryBrush}" BorderBrush="{ThemeResource CardStrokeColorDefaultBrush}" BorderThickness="1">
                          <Grid>
                            <Border CornerRadius="5"/>
                            <Grid Width="32" Height="32"><Image/><FontIcon Glyph="&#xE774;" FontSize="20"/></Grid>
                          </Grid>
                        </Border>
                        <StackPanel Grid.Column="1" VerticalAlignment="Center" Spacing="4">
                          <TextBlock Style="{StaticResource BodyStrongTextBlockStyle}" TextWrapping="Wrap" MaxLines="2" TextTrimming="CharacterEllipsis"/>
                          <TextBlock Style="{StaticResource CaptionTextBlockStyle}" Foreground="{ThemeResource TextFillColorSecondaryBrush}" TextWrapping="NoWrap" TextTrimming="CharacterEllipsis"/>
                          <TextBlock Style="{StaticResource CaptionTextBlockStyle}" Foreground="{ThemeResource TextFillColorTertiaryBrush}"/>
                        </StackPanel>
                      </Grid>
                    </Button>)");
                Automation::AutomationProperties::SetAutomationId(button, L"FennHomeRow-" + rowId);
                button.Click([this, rowId, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const&) {
                    if (!alive.expired() && enabled && activate) activate(rowId);
                });
                card.rows.Children().Append(button);
            } else {
                button = Load<Button>(
                    LR"(<Button xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Style="{StaticResource SubtleButtonStyle}" HorizontalAlignment="Stretch" HorizontalContentAlignment="Stretch" Padding="8,6,8,6" Height="56">
                      <Grid ColumnSpacing="12">
                        <Grid.ColumnDefinitions><ColumnDefinition Width="40"/><ColumnDefinition Width="*"/><ColumnDefinition Width="Auto"/></Grid.ColumnDefinitions>
                        <Border Width="40" Height="40" CornerRadius="4" Background="{ThemeResource ControlFillColorSecondaryBrush}">
                          <Grid Width="24" Height="24"><Image/><FontIcon Glyph="&#xE774;" FontSize="18"/></Grid>
                        </Border>
                        <StackPanel Grid.Column="1" VerticalAlignment="Center">
                          <TextBlock Style="{StaticResource BodyTextBlockStyle}" TextWrapping="NoWrap" TextTrimming="CharacterEllipsis"/>
                          <TextBlock Style="{StaticResource CaptionTextBlockStyle}" Foreground="{ThemeResource TextFillColorSecondaryBrush}" TextWrapping="NoWrap" TextTrimming="CharacterEllipsis"/>
                        </StackPanel>
                        <TextBlock Grid.Column="2" Style="{StaticResource CaptionTextBlockStyle}" Foreground="{ThemeResource TextFillColorTertiaryBrush}" VerticalAlignment="Center"/>
                      </Grid>
                    </Button>)");
                Automation::AutomationProperties::SetAutomationId(button, L"FennHomeRow-" + rowId);
                button.Click([this, rowId, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const&) {
                    if (!alive.expired() && enabled && activate) activate(rowId);
                });
                card.rows.Children().Append(button);
            }
            auto grid = button.Content().as<Grid>();
            if (preview) {
                ApplyPreviewRow(grid, item);
            } else {
                ApplyIcon(grid.Children().GetAt(0).as<Border>().Child().as<Grid>(), item);
                auto text = grid.Children().GetAt(1).as<StackPanel>();
                text.Children().GetAt(0).as<TextBlock>().Text(item.GetNamedString(L"label"));
                text.Children().GetAt(1).as<TextBlock>().Text(item.GetNamedString(L"detail"));
                grid.Children().GetAt(2).as<TextBlock>().Text(item.GetNamedString(L"caption"));
            }
            Automation::AutomationProperties::SetName(button, item.GetNamedString(L"label"));
            Automation::AutomationProperties::SetHelpText(button, item.GetNamedString(L"detail"));
            ToolTipService::SetToolTip(button, winrt::box_value(item.GetNamedString(L"label")));
        }
        // History and Bookmarks glyphs from the system icon font.
        card.emptyIcon.Glyph(id == L"recent" ? L"\xE81C" : L"\xE8A4");
        const auto emptyTitle = list.GetNamedString(L"emptyTitle", L"");
        card.emptyTitle.Text(emptyTitle);
        card.emptyTitle.Visibility(emptyTitle.empty() ? Visibility::Collapsed : Visibility::Visible);
        card.emptyHint.Text(list.GetNamedString(L"empty"));
        card.empty = rows.Size() == 0 && !card.hidden && !list.GetNamedBoolean(L"loading", false);
        card.emptyPanel.Visibility(card.empty ? Visibility::Visible : Visibility::Collapsed);
    }
    // A homeImages envelope: validated in full before anything is cached.
    void AddImages(Object const& envelope) {
        auto images = envelope.GetNamedArray(L"images");
        if (!images.Size() || images.Size() > 32) winrt::throw_hresult(E_INVALIDARG);
        size_t pixels{};
        for (auto value : images) {
            auto image = value.GetObject();
            if (!ImageId(image.GetNamedString(L"id"))) winrt::throw_hresult(E_INVALIDARG);
            Object wrapper;
            wrapper.Insert(L"image", image);
            NativeJson::ValidateImage(wrapper, pixels, {320, 131072});
        }
        for (auto value : images) {
            auto image = value.GetObject();
            const auto id = image.GetNamedString(L"id");
            auto bitmap = NativeJson::DecodeImage(image);
            if (!imageCache.count(id)) imageOrder.push_back(id);
            imageCache.insert_or_assign(id, bitmap);
            imageRequested.erase(id);
            if (auto waiting = imageWaiters.extract(id))
                for (auto& apply : waiting.mapped()) apply(bitmap);
        }
        while (imageOrder.size() > kImageCache) {
            imageCache.erase(imageOrder.front());
            imageOrder.pop_front();
        }
    }
    // The cached bitmap, or null: then `waiter` runs when it arrives, and the
    // ID is asked for once.
    Microsoft::UI::Xaml::Media::Imaging::WriteableBitmap Bitmap(
        winrt::hstring const& id,
        std::function<void(Microsoft::UI::Xaml::Media::Imaging::WriteableBitmap const&)> waiter) {
        if (auto found = imageCache.find(id); found != imageCache.end()) return found->second;
        auto& waiting = imageWaiters[id];
        if (waiting.size() >= 16) waiting.erase(waiting.begin());
        waiting.push_back(std::move(waiter));
        if (imageRequested.insert(id).second) imageMissing.push_back(id);
        return nullptr;
    }
    void FlushMissingImages() {
        if (imageMissing.empty()) return;
        auto ids = std::exchange(imageMissing, {});
        if (requestImages) requestImages(ids);
    }
    void ApplyPreviewRow(Microsoft::UI::Xaml::Controls::Grid const& grid, Object const& item) {
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        auto frame = grid.Children().GetAt(0).as<Border>().Child().as<Grid>();
        auto picture = frame.Children().GetAt(0).as<Border>();
        auto slot = frame.Children().GetAt(1).as<Grid>();
        ApplyIcon(slot, item);
        auto text = grid.Children().GetAt(1).as<StackPanel>();
        text.Children().GetAt(0).as<TextBlock>().Text(item.GetNamedString(L"label"));
        text.Children().GetAt(1).as<TextBlock>().Text(item.GetNamedString(L"detail"));
        text.Children().GetAt(2).as<TextBlock>().Text(item.GetNamedString(L"caption"));
        auto show = [picture, slot](Media::Imaging::WriteableBitmap const& bitmap) {
            if (bitmap) {
                Media::ImageBrush brush;
                brush.ImageSource(bitmap);
                brush.Stretch(Media::Stretch::UniformToFill);
                picture.Background(brush);
            } else {
                picture.Background(nullptr);
            }
            slot.Visibility(bitmap ? Visibility::Collapsed : Visibility::Visible);
        };
        const auto id = item.GetNamedString(L"previewId", L"");
        picture.Tag(winrt::box_value(id));
        if (id.empty()) {
            show(nullptr);
            return;
        }
        show(Bitmap(id, [weak = winrt::make_weak(picture), id, show](auto const& bitmap) {
            if (auto current = weak.get(); current && winrt::unbox_value_or<winrt::hstring>(current.Tag(), L"") == id)
                show(bitmap);
        }));
    }
    void UpdateGreeting() {
        if (!enabled) return;
        auto text = state.GetNamedString(L"name", L"");
        if (state.HasKey(L"greetings") &&
            state.GetNamedValue(L"greetings").ValueType() != winrt::Windows::Data::Json::JsonValueType::Null) {
            auto chosen = state.GetNamedObject(L"greetings").GetNamedString(GreetingKey(), L"");
            if (!chosen.empty()) text = chosen;
        }
        if (heading.Text() != text) heading.Text(text);
    }
    void ApplyIcon(Microsoft::UI::Xaml::Controls::Grid const& slot, Object const& item) {
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        auto icon = slot.Children().GetAt(0).as<Image>();
        auto glyph = slot.Children().GetAt(1);
        auto show = [icon, glyph](Media::ImageSource const& source) {
            icon.Source(source);
            icon.Visibility(source ? Visibility::Visible : Visibility::Collapsed);
            glyph.Visibility(source ? Visibility::Collapsed : Visibility::Visible);
        };
        const auto id = item.GetNamedString(L"imageId", L"");
        slot.Tag(winrt::box_value(id));
        if (!id.empty()) {
            show(Bitmap(id, [weak = winrt::make_weak(slot), id, show](auto const& bitmap) {
                if (auto current = weak.get();
                    current && winrt::unbox_value_or<winrt::hstring>(current.Tag(), L"") == id)
                    show(bitmap);
            }));
            return;
        }
        const bool present = item.HasKey(L"image") && item.GetNamedValue(L"image").ValueType() !=
                                                          winrt::Windows::Data::Json::JsonValueType::Null;
        show(present ? Media::ImageSource(NativeJson::DecodeImage(item.GetNamedObject(L"image"))) : nullptr);
    }
    void Apply(Object const& value) {
        ApplyPresentation(value);
        FlushMissingImages();
    }
    void ApplyPresentation(Object const& value) {
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        enabled = value.GetNamedBoolean(L"enabled", false);
        // A new Home tab carries Firefox's arrival number: each number not yet
        // played plays the arrival light once its field has a place (an older
        // Home tab, selected again, has a smaller one). Leaving Home stops it.
        const double arrival = enabled ? value.GetNamedNumber(L"arrival", 0) : 0;
        arrivalComet = enabled && value.GetNamedBoolean(L"arrivalComet", false);
        if (arrival > lastArrival) {
            lastArrival = arrival;
            arrivalPending = true;
        }
        if (!enabled) {
            arrivalPending = false;
            StopArrival();
        }
        editor = enabled && value.HasKey(L"shortcutEditor") &&
                         value.GetNamedValue(L"shortcutEditor").ValueType() !=
                             winrt::Windows::Data::Json::JsonValueType::Null
                     ? value.GetNamedObject(L"shortcutEditor")
                     : Object(nullptr);
        editDone = enabled ? value.GetNamedString(L"editDone", L"") : winrt::hstring();
        if (editing && !CanEdit()) {
            editing = false;
            if (tileMenu) tileMenu.Hide();
            if (editFlyout) editFlyout.Hide();
            UpdateJiggle();
        }
        // With editing available the section stays, so Add remains reachable
        // after every shortcut is dismissed.
        const bool anyShortcuts = enabled && (value.GetNamedArray(L"shortcuts").Size() || editor);
        const auto lists =
            enabled && value.HasKey(L"lists") ? value.GetNamedArray(L"lists") : winrt::Windows::Data::Json::JsonArray();
        const auto sublineText = enabled ? value.GetNamedString(L"subline", L"") : winrt::hstring();
        heading.Visibility(enabled ? Visibility::Visible : Visibility::Collapsed);
        subline.Visibility(sublineText.empty() ? Visibility::Collapsed : Visibility::Visible);
        shortcutsSection.Visibility(anyShortcuts ? Visibility::Visible : Visibility::Collapsed);
        cardCount = lists.Size();
        shortcutsScroll.Visibility(anyShortcuts || lists.Size() ? Visibility::Visible : Visibility::Collapsed);
        if (state.Stringify() == value.Stringify()) {
            ApplyEditing(false);
            return;
        }
        bool sameRows = enabled && state.GetNamedBoolean(L"enabled", false);
        if (sameRows) {
            auto before = state.GetNamedArray(L"shortcuts"), after = value.GetNamedArray(L"shortcuts");
            sameRows = before.Size() == after.Size();
            for (uint32_t i = 0; sameRows && i < before.Size(); ++i)
                sameRows = before.GetObjectAt(i).GetNamedString(L"id") == after.GetObjectAt(i).GetNamedString(L"id");
        }
        state = value;
        if (!sameRows) shortcuts.Children().Clear();
        if (!enabled) {
            ApplyEditing(!sameRows);
            return;
        }
        for (uint32_t i = 0; i < lists.Size(); ++i) ApplyCard(cardViews[i], lists.GetObjectAt(i));
        for (uint32_t i = lists.Size(); i < 2; ++i) cardViews[i].id = L"";
        UpdateGreeting();
        subline.Text(value.GetNamedString(L"subline", L""));
        shortcutsHeader.Text(value.GetNamedString(L"shortcutsLabel"));
        Automation::AutomationProperties::SetName(shortcuts, value.GetNamedString(L"shortcutsLabel"));
        uint32_t index{};
        for (auto row : value.GetNamedArray(L"shortcuts")) {
            auto item = row.GetObject();
            auto id = item.GetNamedString(L"id");
            Grid cell{nullptr};
            if (sameRows) {
                cell = shortcuts.Children().GetAt(index++).as<Grid>();
            } else {
                // A shortcut tile in the style of Start's pinned apps (owner,
                // 2026-11-21): a subtle stock button stretched to its column,
                // its hover fill the only surface, holding the bare 32-DIP
                // icon over a one-line caption. The edit-mode options badge (a
                // sibling, not nested) sits on the icon's top-right corner.
                cell = Load<Grid>(
                    LR"(<Grid xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">
                      <Button Style="{StaticResource SubtleButtonStyle}" HorizontalAlignment="Stretch" HorizontalContentAlignment="Stretch" Height="84" Padding="4,14,4,10">
                        <StackPanel Spacing="10">
                          <Border Width="32" Height="32" HorizontalAlignment="Center">
                            <Grid Width="32" Height="32"><Image/><FontIcon Glyph="&#xE774;" FontSize="24"/></Grid>
                          </Border>
                          <TextBlock Style="{StaticResource CaptionTextBlockStyle}" TextWrapping="NoWrap" TextTrimming="CharacterEllipsis" TextAlignment="Center"/>
                        </StackPanel>
                      </Button>
                      <Button Width="24" Height="24" Padding="0" CornerRadius="12" HorizontalAlignment="Center" VerticalAlignment="Top" Margin="40,2,0,0" Visibility="Collapsed">
                        <FontIcon Glyph="&#xE712;" FontSize="10"/>
                      </Button>
                    </Grid>)");
                cell.Tag(winrt::box_value(id));
                auto button = cell.Children().GetAt(0).as<Button>();
                auto badge = cell.Children().GetAt(1).as<Button>();
                button.Tag(winrt::box_value(id));
                Automation::AutomationProperties::SetAutomationId(button, L"FennNewTabShortcut-" + id);
                // Hover lifts a tile 3 DIP (owner, 2026-11-22), through WinUI's
                // implicit translation transition; not in edit mode or with the
                // Windows animation setting off.
                Vector3Transition lift;
                lift.Duration(std::chrono::milliseconds(150));
                button.TranslationTransition(lift);
                button.PointerEntered([this](auto const& sender, auto const&) {
                    if (!editing && winrt::Windows::UI::ViewManagement::UISettings().AnimationsEnabled())
                        sender.template as<UIElement>().Translation({0, -3, 0});
                });
                auto settle = [](winrt::Windows::Foundation::IInspectable const& sender,
                                 Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&) {
                    sender.as<UIElement>().Translation({0, 0, 0});
                };
                button.PointerExited(settle);
                button.PointerCanceled(settle);
                button.PointerCaptureLost(settle);
                Automation::AutomationProperties::SetAutomationId(badge, L"FennNewTabShortcutOptions-" + id);
                // The cell owns these handlers: hold it weakly.
                auto weakCell = winrt::make_weak(cell);
                button.Click([this, id, weakCell, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const&) {
                    if (alive.expired() || !enabled) return;
                    if (editing) {
                        if (auto owner = weakCell.get()) OpenTileMenu(id, owner);
                    } else if (activate)
                        activate(id);
                });
                badge.Click([this, id, weakCell, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const&) {
                    if (alive.expired() || !enabled || !editing) return;
                    if (auto owner = weakCell.get()) OpenTileMenu(id, owner);
                });
                Centre(cell);
                shortcuts.Children().Append(cell);
            }
            auto button = cell.Children().GetAt(0).as<Button>();
            auto badge = cell.Children().GetAt(1).as<Button>();
            auto contents = button.Content().as<StackPanel>();
            ApplyIcon(contents.Children().GetAt(0).as<Border>().Child().as<Grid>(), item);
            contents.Children().GetAt(1).as<TextBlock>().Text(item.GetNamedString(L"label"));
            ToolTipService::SetToolTip(button, winrt::box_value(item.GetNamedString(L"label")));
            Automation::AutomationProperties::SetName(button, item.GetNamedString(L"label"));
            const auto options = item.GetNamedString(L"options", L"");
            Automation::AutomationProperties::SetName(badge, options);
            ToolTipService::SetToolTip(badge, options.empty() ? nullptr : winrt::box_value(options));
            button.ContextFlyout(editor ? TileMenu() : nullptr);
        }
        ApplyEditing(!sameRows);
    }
    void StopArrival() {
        if (!glow) return;
        Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(glowHost, nullptr);
        glow = nullptr;
        glowTrack = nullptr;
        glowWash = nullptr;
    }
    // The accent turned by `shift` degrees of hue, at a lightness that reads
    // on the page: lighter on a dark page, mid-tone on a light one.
    static winrt::Windows::UI::Color Hue(winrt::Windows::UI::Color color, float shift, bool dark) {
        const float r = color.R / 255.f, g = color.G / 255.f, b = color.B / 255.f;
        const float high = (std::max)({r, g, b}), low = (std::min)({r, g, b}), range = high - low;
        float hue = 0, saturation = 0, lightness = (high + low) / 2;
        if (range > 1e-4f) {
            saturation = range / (1 - std::fabs(2 * lightness - 1));
            hue = high == r   ? 60 * std::fmod((g - b) / range + 6, 6.f)
                  : high == g ? 60 * ((b - r) / range + 2)
                              : 60 * ((r - g) / range + 4);
        }
        hue = std::fmod(hue + shift + 360, 360.f);
        lightness = dark ? (std::max)(lightness, 0.68f) : (std::clamp)(lightness, 0.42f, 0.55f);
        saturation = (std::min)(saturation, 1.f);
        const float chroma = (1 - std::fabs(2 * lightness - 1)) * saturation;
        const float x = chroma * (1 - std::fabs(std::fmod(hue / 60, 2.f) - 1)), m = lightness - chroma / 2;
        const float table[6][3]{{chroma, x, 0}, {x, chroma, 0}, {0, chroma, x},
                                {0, x, chroma}, {x, 0, chroma}, {chroma, 0, x}};
        const int sector = int(hue / 60) % 6;
        auto byte = [&](int i) { return uint8_t(std::lround((std::clamp)(table[sector][i] + m, 0.f, 1.f) * 255)); };
        return {255, byte(0), byte(1), byte(2)};
    }
    // The arrival light (owner, 2026-11-21): a comet of the accent colour
    // rises from below the window along the field's centre line, behind the
    // cards, lighting the page round it, accelerating, and strikes the field's
    // bottom edge: a flare bursts there, a flash shoots along the edge, a
    // ripple spreads, and the field's rim lights sharply, with a two-scale bloom
    // and a soft pool round the field, the rim's colours drifting along it.
    // Kept restrained (owner: it should draw attention to the field without
    // being too much). Off with the Windows animation setting and in high
    // contrast. It recomposes every frame while it plays, so it plays only
    // once per Home.
    void PlayArrival(double height, double top, double fieldHeight, double left, double width) {
        using namespace Microsoft::UI::Composition;
        using winrt::Windows::UI::ViewManagement::UIColorType;
        arrivalPending = false;
        StopArrival();
        winrt::Windows::UI::ViewManagement::UISettings settings;
        if (!settings.AnimationsEnabled()) return;
        EnterSections();
        if (winrt::Windows::UI::ViewManagement::AccessibilitySettings().HighContrast()) return;
        if (winrt::Windows::Foundation::Rect bounds{}; fieldBounds && fieldBounds(bounds)) {
            left = bounds.X;
            top = bounds.Y;
            width = bounds.Width;
            fieldHeight = bounds.Height;
        }
        auto compositor =
            Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(glowHost).Compositor();
        glow = compositor.CreateContainerVisual();
        glow.Size({float(left * 2 + width), float(height)});
        // No clip here: a clip on a LayerVisual's parent displaced the layer's
        // content.
        Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::SetElementChildVisual(glowHost, glow);

        const bool dark = glowHost.ActualTheme() == Microsoft::UI::Xaml::ElementTheme::Dark;
        const auto accent = settings.GetColorValue(UIColorType::Accent);
        // The light runs just outside the field's border, round its corners.
        const float w = float(width) + 2.5f, h = float(fieldHeight) + 2.5f,
                    radius = (std::min)(h / 2, fieldCorner + 1.25f);
        const auto total = std::chrono::milliseconds(3600);
        // With the comet, it strikes the field 0.7 s in (owner, 2026-11-21:
        // quicker) and the rim then glows; without it, the rim glows as the
        // sections arrive.
        const float meet = arrivalComet ? 0.19f : 0.05f;
        auto smooth = compositor.CreateCubicBezierEasingFunction({0.4f, 0.f}, {0.2f, 1.f});
        auto linear = compositor.CreateLinearEasingFunction();
        auto batch = compositor.CreateScopedBatch(CompositionBatchTypes::Animation);
        // A gentle swell in and out for the glow without the comet (owner,
        // 2026-11-24: the animation should be smooth).
        auto swell = compositor.CreateCubicBezierEasingFunction({0.45f, 0.f}, {0.55f, 1.f});
        auto fade = [&](Visual const& visual, std::initializer_list<std::pair<float, float>> keys,
                        CompositionEasingFunction const& easing = nullptr) {
            auto animation = compositor.CreateScalarKeyFrameAnimation();
            for (auto const& [at, value] : keys) animation.InsertKeyFrame(at, value, easing ? easing : smooth);
            animation.Duration(total);
            visual.Opacity(0);
            visual.StartAnimation(L"Opacity", animation);
        };

        // One brush for every stroke, its hues drifting along the border.
        auto hues = compositor.CreateLinearGradientBrush();
        hues.MappingMode(CompositionMappingMode::Absolute);
        hues.StartPoint({0, 0});
        hues.EndPoint({w, 0});
        hues.ExtendMode(CompositionGradientExtendMode::Mirror);
        for (auto const& [at, shift] : {std::pair{0.f, -40.f}, std::pair{0.5f, 0.f}, std::pair{1.f, 40.f}})
            hues.ColorStops().Append(compositor.CreateColorGradientStop(at, Hue(accent, shift, dark)));
        auto drift = compositor.CreateVector2KeyFrameAnimation();
        drift.InsertKeyFrame(0.f, {0, 0});
        drift.InsertKeyFrame(1.f, {-w * 0.6f, 0}, linear);
        drift.Duration(total);
        hues.StartAnimation(L"Offset", drift);

        // The light's bloom, at two scales as real glare has: a tight bright
        // core in an inner layer, inside an outer layer whose wide, faint
        // haze spreads over the page around the field.
        auto bloom = [&](float blur, float opacity) {
            auto layer = compositor.CreateLayerVisual();
            layer.Size(glow.Size());
            auto shadow = compositor.CreateDropShadow();
            shadow.BlurRadius(blur);
            shadow.Color(Hue(accent, 0, dark));
            shadow.Opacity(opacity);
            shadow.SourcePolicy(CompositionDropShadowSourcePolicy::InheritFromVisualContent);
            layer.Shadow(shadow);
            return layer;
        };
        auto haze = bloom(40, dark ? 0.18f : 0.16f);
        glow.Children().InsertAtTop(haze);
        auto layer = bloom(4, dark ? 0.25f : 0.3f);
        haze.Children().InsertAtTop(layer);
        glowTrack = compositor.CreateContainerVisual();
        glowTrack.Offset({float(left), float(top), 0});
        layer.Children().InsertAtTop(glowTrack);
        // A stroke along the path just outside the field's border (its top
        // left at -1.25, -1.25 in the field's space), its visual padded so a
        // thick stroke is not clipped.
        auto stroke = [&](float length, float thickness, float opacity) {
            const float pad = thickness / 2 + 1;
            auto visual = compositor.CreateShapeVisual();
            visual.Size({w + 2 * pad, h + 2 * pad});
            visual.Offset({-1.25f - pad, -1.25f - pad, 0});
            visual.Opacity(opacity);
            auto outline = compositor.CreateRoundedRectangleGeometry();
            outline.Size({w, h});
            outline.Offset({pad, pad});
            outline.CornerRadius({radius, radius});
            outline.TrimEnd(length);
            auto shape = compositor.CreateSpriteShape(outline);
            shape.StrokeBrush(hues);
            shape.StrokeThickness(thickness);
            shape.StrokeStartCap(CompositionStrokeCap::Round);
            shape.StrokeEndCap(CompositionStrokeCap::Round);
            visual.Shapes().Append(shape);
            return std::pair{visual, outline};
        };

        // The field's glow: no line (owner, 2026-11-24: a 1-DIP rim read as a
        // solid outline), but ten faint strokes along the border, thin ones
        // dense at it, wider ones fewer, so the light thins smoothly to nothing
        // about 8 DIP out (and a little way in, behind the field's fill).
        // Faint by design (owner, 2026-11-20: the first outline was far too
        // intense, dark mode most of all).
        auto rim = compositor.CreateContainerVisual();
        constexpr int layers = 10;
        for (int i = 1; i <= layers; ++i)
            rim.Children().InsertAtTop(
                stroke(1, 1.5f + 15 * std::pow(float(i) / layers, 1.6f), dark ? 0.045f : 0.05f).first);
        if (arrivalComet)
            fade(rim, {{0.f, 0.f},
                       {meet - 0.005f, 0.f},
                       {meet + 0.03f, 1.f},
                       {meet + 0.15f, 0.8f},
                       {0.7f, 0.5f},
                       {1.f, 0.f}});
        else
            fade(rim, {{0.f, 0.f}, {0.04f, 0.f}, {0.24f, 1.f}, {0.42f, 0.85f}, {0.75f, 0.4f}, {1.f, 0.f}}, swell);
        glowTrack.Children().InsertAtTop(rim);

        // Light on the page: soft accent washes in Home's layer, below the
        // field, greeting, tiles and cards, whose translucent fills let it
        // through (dark fills almost entirely, light ones about a third).
        // (Composition lights on the page's visuals were tried and dropped:
        // the page's colour is the window backdrop, which they cannot reach,
        // and the cards' fills are nearly transparent, so they barely showed.)
        glowWash = compositor.CreateContainerVisual();
        glowWash.Offset({float(left), float(top), 0});
        // Never over the 40-DIP toolbar: clipped in its own (field-relative)
        // space. Safe here, as no LayerVisual is inside it.
        auto page = compositor.CreateRectangleGeometry();
        page.Offset({-float(left), 40 - float(top)});
        page.Size({float(left * 2 + width), float(height) - 40});
        glowWash.Clip(compositor.CreateGeometricClip(page));
        glow.Children().InsertAtBottom(glowWash);
        auto wash = [&](float width, float height, float strength, float shift = 0, ContainerVisual parent = nullptr) {
            auto visual = compositor.CreateSpriteVisual();
            visual.Size({width, height});
            auto brush = compositor.CreateRadialGradientBrush();
            // A bell-shaped falloff: a gradient with a corner in its slope
            // shows a ring there.
            for (int i = 0; i <= 10; ++i) {
                const float at = i / 10.f, share = std::exp(-4.5f * at * at) * (1 - at * at);
                auto color = Hue(accent, shift, dark);
                color.A = uint8_t(std::lround(255 * strength * share));
                brush.ColorStops().Append(compositor.CreateColorGradientStop(at, color));
            }
            visual.Brush(brush);
            (parent ? parent : glowWash).Children().InsertAtTop(visual);
            return visual;
        };
        constexpr float poolSide = 160, poolEnd = 110;
        auto pool = wash(w + 2 * poolSide, h + 2 * poolEnd, dark ? 0.09f : 0.07f);
        pool.Offset({-2 - poolSide, -2 - poolEnd, 0});
        if (arrivalComet)
            fade(pool, {{0.f, 0.f}, {meet - 0.005f, 0.f}, {meet + 0.05f, 1.f}, {0.7f, 0.6f}, {1.f, 0.f}});
        else
            fade(pool, {{0.f, 0.f}, {0.04f, 0.f}, {0.26f, 1.f}, {0.7f, 0.5f}, {1.f, 0.f}}, swell);

        if (arrivalComet) {
            // The comet (owner, 2026-11-21: the haze read as a blob): a small
            // bright head of the accent with a tapering tail rises from below the
            // window along the field's centre line, behind the cards, lighting the
            // page round it with a pool that rides with it, and strikes the field's
            // bottom edge (below).
            // A soft spot whose brightest point is at `centre` (relative to the
            // sprite), falling off across `radius` of it: a tail is a spot centred
            // on its top edge, reaching down its whole length.
            auto spot = [&](float width, float height, float strength, ContainerVisual const& parent,
                            winrt::Windows::Foundation::Numerics::float2 centre = {0.5f, 0.5f},
                            winrt::Windows::Foundation::Numerics::float2 reach = {0.5f, 0.5f}) {
                auto visual = wash(width, height, strength, 0, parent);
                auto brush = visual.Brush().as<CompositionRadialGradientBrush>();
                brush.EllipseCenter(centre);
                brush.EllipseRadius(reach);
                return visual;
            };
            const float centreLine = float(width) / 2, bottom = float(fieldHeight);
            constexpr float tail = 220, poolReach = 180;
            auto comet = compositor.CreateContainerVisual();
            glowWash.Children().InsertAtTop(comet);
            spot(2 * poolReach, 2 * poolReach, dark ? 0.12f : 0.1f, comet).Offset({-poolReach, -poolReach, 0});
            spot(26, tail, dark ? 0.35f : 0.4f, comet, {0.5f, 0}, {0.5f, 1}).Offset({-13, 0, 0});
            spot(4, tail * 0.75f, dark ? 0.85f : 0.9f, comet, {0.5f, 0}, {0.5f, 1}).Offset({-2, 0, 0});
            spot(22, 22, 1, comet).Offset({-11, -11, 0});
            // Field-relative: the window's bottom edge is height - top below the
            // field's top; the head starts just below it, tail and all hidden.
            // A straight path whose angle varies a little each arrival (owner,
            // 2026-11-21: a bent path wiggled): it starts within a quarter of the
            // field's width of its centre line and strikes within 5%, so some
            // arrivals climb almost straight up and others more diagonally.
            std::mt19937 random{std::random_device{}()};
            auto vary = [&](float spread) { return std::uniform_real_distribution<float>(-spread, spread)(random); };
            const winrt::Windows::Foundation::Numerics::float3 launch{centreLine + vary(w * 0.25f),
                                                                      float(height - top) + 24, 0},
                strike{centreLine + vary(w * 0.05f), bottom, 0};
            const float strikeX = strike.x;
            // Heading: the tail trails straight back along the path.
            comet.RotationAngleInDegrees(std::atan2(strike.x - launch.x, launch.y - strike.y) * 180 / 3.14159265f);
            // Accelerating all the way, fastest at the strike (owner, 2026-11-21:
            // slowing before the field made no sense).
            auto flight = compositor.CreateCubicBezierEasingFunction({0.5f, 0.05f}, {0.95f, 0.75f});
            auto climb = compositor.CreateVector3KeyFrameAnimation();
            climb.InsertKeyFrame(0.f, launch);
            climb.InsertKeyFrame(meet, strike, flight);
            climb.InsertKeyFrame(1.f, strike, linear);
            climb.Duration(total);
            comet.Offset(launch);
            comet.StartAnimation(L"Offset", climb);
            // Gone the instant it strikes: it hits the field rather than merging.
            fade(comet, {{0.f, 0.f}, {0.03f, 1.f}, {meet, 1.f}, {meet + 0.012f, 0.f}, {1.f, 0.f}});
            // The strike. A short, bright flare bursts flat against the field's
            // bottom edge where it hit; a flash shoots sideways along that edge;
            // a ripple spreads out from the point of impact.
            auto burst = [&](float width, float height, float strength,
                             winrt::Windows::Foundation::Numerics::float3 from,
                             winrt::Windows::Foundation::Numerics::float3 to, float grow, float hold, float gone,
                             bool ring = false) {
                auto visual = spot(width, height, strength, glowWash);
                if (ring) {
                    // Clear in the middle, brightest towards the edge.
                    auto brush = visual.Brush().as<CompositionRadialGradientBrush>();
                    brush.ColorStops().Clear();
                    auto color = Hue(accent, 0, dark);
                    for (auto const& [at, share] :
                         {std::pair{0.f, 0.f}, std::pair{0.45f, 0.06f}, std::pair{0.7f, 0.6f}, std::pair{0.82f, 1.f},
                          std::pair{0.92f, 0.45f}, std::pair{1.f, 0.f}}) {
                        color.A = uint8_t(std::lround(255 * strength * share));
                        brush.ColorStops().Append(compositor.CreateColorGradientStop(at, color));
                    }
                }
                visual.Offset({strikeX - width / 2, bottom - height / 2, 0});
                visual.CenterPoint({width / 2, height / 2, 0});
                auto scale = compositor.CreateVector3KeyFrameAnimation();
                scale.InsertKeyFrame(0.f, from);
                scale.InsertKeyFrame(meet, from, linear);
                scale.InsertKeyFrame(meet + grow, to, smooth);
                scale.InsertKeyFrame(1.f, to, linear);
                scale.Duration(total);
                visual.StartAnimation(L"Scale", scale);
                fade(visual, {{0.f, 0.f},
                              {meet - 0.003f, 0.f},
                              {meet + 0.006f, 1.f},
                              {meet + hold, 1.f},
                              {meet + gone, 0.f},
                              {1.f, 0.f}});
            };
            burst(90, 22, 1, {0.4f, 0.6f, 1}, {1.4f, 1, 1}, 0.03f, 0.01f, 0.1f);
            burst(w * 0.9f, 70, dark ? 0.45f : 0.4f, {0.1f, 1, 1}, {1, 1, 1}, 0.07f, 0.02f, 0.28f);
            burst(w * 0.5f, 200, dark ? 0.22f : 0.18f, {0.15f, 0.15f, 1}, {1.3f, 1.3f, 1}, 0.16f, 0.02f, 0.2f, true);
        }

        batch.End();
        batch.Completed([this, current = glow, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const&) {
            if (!alive.expired() && glow == current) StopArrival();
        });
    }
    // Home's sections arrive (owner, 2026-11-22): the greeting, subline, Quick
    // access and cards fade in and rise 12 DIP, staggered, while the field
    // stays put and glows. Only with a new Home tab's arrival, never on the
    // startup tab's cached first paint, and not with the Windows animation
    // setting off.
    void EnterSections() {
        using namespace Microsoft::UI::Composition;
        auto compositor =
            Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(glowHost).Compositor();
        auto settle = compositor.CreateCubicBezierEasingFunction({0.1f, 0.9f}, {0.2f, 1.f});
        int delay = 0;
        for (Microsoft::UI::Xaml::UIElement const& element :
             {Microsoft::UI::Xaml::UIElement(heading), Microsoft::UI::Xaml::UIElement(subline),
              Microsoft::UI::Xaml::UIElement(shortcutsSection), Microsoft::UI::Xaml::UIElement(cards)}) {
            auto visual = Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(element);
            auto opacity = compositor.CreateScalarKeyFrameAnimation();
            opacity.InsertKeyFrame(0.f, 0.f);
            opacity.InsertKeyFrame(1.f, 1.f, settle);
            auto rise = compositor.CreateVector3KeyFrameAnimation();
            rise.InsertKeyFrame(0.f, {0, 12, 0});
            rise.InsertKeyFrame(1.f, {0, 0, 0}, settle);
            for (KeyFrameAnimation animation : {KeyFrameAnimation(opacity), KeyFrameAnimation(rise)}) {
                animation.Duration(std::chrono::milliseconds(420));
                animation.DelayTime(std::chrono::milliseconds(delay));
                animation.DelayBehavior(AnimationDelayBehavior::SetInitialValueBeforeDelay);
            }
            visual.StartAnimation(L"Opacity", opacity);
            visual.StartAnimation(L"Translation", rise);
            delay += 60;
        }
    }
    // Rotation about each cell's centre, kept current as the grid resizes it.
    static void Centre(Microsoft::UI::Xaml::FrameworkElement const& element) {
        element.SizeChanged([](auto const& sender, Microsoft::UI::Xaml::SizeChangedEventArgs const& args) {
            const auto size = args.NewSize();
            sender.template as<Microsoft::UI::Xaml::UIElement>().CenterPoint({size.Width / 2, size.Height / 2, 0});
        });
    }
    Object Row(winrt::hstring const& id) const {
        if (!state || !state.GetNamedBoolean(L"enabled", false)) return nullptr;
        for (auto row : state.GetNamedArray(L"shortcuts"))
            if (row.GetObject().GetNamedString(L"id") == id) return row.GetObject();
        return nullptr;
    }
    winrt::hstring Label(const wchar_t* key) const { return editor ? editor.GetNamedString(key, L"") : L""; }
    void SetEditing(bool on) {
        if (on && !CanEdit()) on = false;
        if (editing == on) return;
        editing = on;
        if (!on) {
            if (tileMenu) tileMenu.Hide();
            if (editFlyout) editFlyout.Hide();
        }
        ApplyEditing(true);
    }
    // Edit's label and glyph, badges, the Add tile and the jiggle. `restart`
    // restarts the jiggle (edit mode toggled or the cells were rebuilt).
    void ApplyEditing(bool restart) {
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        const auto editLabel =
            editing ? editDone : (enabled ? state.GetNamedString(L"shortcutsEdit", L"") : winrt::hstring());
        if (shortcutsEditLabel.Text() != editLabel) shortcutsEditLabel.Text(editLabel);
        shortcutsEditGlyph.Glyph(editing ? L"\xE73E" : L"\xE70F");
        Automation::AutomationProperties::SetName(shortcutsEdit, editLabel);
        shortcutsEdit.Visibility(CanEdit() && !editLabel.empty() ? Visibility::Visible : Visibility::Collapsed);
        uint32_t addAt{};
        const bool hasAdd = addTile && shortcuts.Children().IndexOf(addTile, addAt);
        for (auto child : shortcuts.Children())
            if (auto cell = child.try_as<Grid>())
                cell.Children().GetAt(1).Visibility(editing && editor ? Visibility::Visible : Visibility::Collapsed);
        if (ApplyCards()) restart = true;
        if (editing && editor) {
            if (!addTile) CreateAddTile();
            auto caption = addTile.Content().as<StackPanel>().Children().GetAt(1).as<TextBlock>();
            caption.Text(Label(L"add"));
            Automation::AutomationProperties::SetName(addTile, Label(L"addName"));
            ToolTipService::SetToolTip(addTile, winrt::box_value(Label(L"addName")));
            if (hasAdd && addAt + 1 != shortcuts.Children().Size()) {
                shortcuts.Children().RemoveAt(addAt);
                shortcuts.Children().Append(addTile);
                restart = true;
            } else if (!hasAdd) {
                shortcuts.Children().Append(addTile);
                restart = true;
            }
        } else if (hasAdd) {
            shortcuts.Children().RemoveAt(addAt);
        }
        if (restart) UpdateJiggle();
    }
    // Which cards show: a hidden card only while editing, faded, with its
    // show button. Returns whether that set changed (the jiggle restarts).
    bool ApplyCards() {
        using namespace Microsoft::UI::Xaml;
        bool changed{}, any{};
        for (uint32_t i = 0; i < 2; ++i) {
            auto& card = cardViews[i];
            const bool present = i < cardCount && !card.id.empty();
            const bool shown = present && (!card.hidden || editing);
            const bool compact = shown && card.empty;
            changed |= std::exchange(card.shown, shown) != shown;
            changed |= std::exchange(card.compact, compact) != compact;
            Compact(card, compact);
            any |= shown;
            card.cell.Visibility(shown ? Visibility::Visible : Visibility::Collapsed);
            card.border.Opacity(card.hidden ? 0.4 : 1.0);
            const auto name = card.hidden ? card.show : card.hide;
            card.badge.Visibility(editing && shown && !name.empty() ? Visibility::Visible : Visibility::Collapsed);
            card.badgeGlyph.Glyph(card.hidden ? L"\xE7B3" : L"\xED1A");
            Automation::AutomationProperties::SetName(card.badge, name);
            Controls::ToolTipService::SetToolTip(card.badge, name.empty() ? nullptr : winrt::box_value(name));
            // While editing the card itself is not a way out of Home.
            card.header.IsHitTestVisible(!editing);
            card.rows.IsHitTestVisible(!editing);
            card.chevron.Visibility(editing ? Visibility::Collapsed : Visibility::Visible);
        }
        cards.Visibility(any ? Visibility::Visible : Visibility::Collapsed);
        return changed;
    }
    // An empty card is a one-line hint below the other card (which then takes
    // the full width): its glyph, title and hint in a row, no title button and
    // no reserved rows. A card with rows keeps its reserved height.
    void Compact(Card& card, bool compact) {
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        card.header.Visibility(compact ? Visibility::Collapsed : Visibility::Visible);
        card.area.MinHeight(compact ? 0 : card.reserve);
        card.border.Padding(compact ? Thickness{16, 10, 48, 10} : Thickness{8, 8, 8, 12});
        card.emptyPanel.Orientation(compact ? Orientation::Horizontal : Orientation::Vertical);
        card.emptyPanel.HorizontalAlignment(compact ? HorizontalAlignment::Left : HorizontalAlignment::Center);
        card.emptyPanel.Spacing(compact ? 12 : 4);
        card.emptyPanel.MaxWidth(compact ? std::numeric_limits<double>::infinity() : 320);
        card.emptyIcon.FontSize(compact ? 16 : 24);
        card.emptyIcon.Margin(compact ? Thickness{} : Thickness{0, 0, 0, 4});
        for (auto text : {card.emptyTitle, card.emptyHint}) {
            text.TextAlignment(compact ? TextAlignment::Left : TextAlignment::Center);
            text.TextWrapping(compact ? TextWrapping::NoWrap : TextWrapping::Wrap);
            text.TextTrimming(compact ? TextTrimming::CharacterEllipsis : TextTrimming::None);
            text.VerticalAlignment(VerticalAlignment::Center);
        }
        card.badge.VerticalAlignment(compact ? VerticalAlignment::Center : VerticalAlignment::Top);
        card.badge.Margin(compact ? Thickness{0, 0, 8, 0} : Thickness{0, 8, 8, 0});
    }
    void CreateAddTile() {
        using namespace Microsoft::UI::Xaml::Controls;
        addTile = Load<Button>(
            LR"(<Button xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Style="{StaticResource SubtleButtonStyle}" HorizontalAlignment="Stretch" HorizontalContentAlignment="Stretch" Height="84" Padding="4,14,4,10">
              <StackPanel Spacing="10">
                <Border Width="32" Height="32" HorizontalAlignment="Center">
                  <FontIcon Glyph="&#xE710;" FontSize="24"/>
                </Border>
                <TextBlock Style="{StaticResource CaptionTextBlockStyle}" TextWrapping="NoWrap" TextTrimming="CharacterEllipsis" TextAlignment="Center"/>
              </StackPanel>
            </Button>)");
        Microsoft::UI::Xaml::Automation::AutomationProperties::SetAutomationId(addTile, L"FennNewTabShortcutAdd");
        addTile.Click([this, alive = std::weak_ptr<int>(lifetime)](auto const&, auto const&) {
            if (!alive.expired() && enabled && editing) ShowEditor(L"", addTile);
        });
        Centre(addTile);
    }
    // iOS-style jiggle while editing: each cell rocks about its centre, out of
    // phase with its neighbours. Off with the Windows animation setting. It
    // recomposes every frame, so it runs only while edit mode is on.
    void UpdateJiggle() {
        for (auto& [element, animation] : jiggles) {
            element.StopAnimation(animation);
            element.Rotation(0);
        }
        jiggles.clear();
        if (!editing || !winrt::Windows::UI::ViewManagement::UISettings().AnimationsEnabled()) return;
        auto compositor =
            Microsoft::UI::Xaml::Hosting::ElementCompositionPreview::GetElementVisual(shortcuts).Compositor();
        uint32_t index{};
        for (auto child : shortcuts.Children()) {
            const float angle = index % 2 ? 1.4f : -1.4f;
            auto animation = compositor.CreateScalarKeyFrameAnimation();
            animation.InsertKeyFrame(0.f, angle);
            animation.InsertKeyFrame(0.5f, -angle);
            animation.InsertKeyFrame(1.f, angle);
            animation.Duration(std::chrono::milliseconds(240 + 20 * (index % 3)));
            animation.IterationBehavior(Microsoft::UI::Composition::AnimationIterationBehavior::Forever);
            animation.Target(L"Rotation");
            child.StartAnimation(animation);
            jiggles.emplace_back(child, animation);
            ++index;
        }
        for (auto& card : cardViews) {
            if (!card.shown) continue;
            const float angle = index % 2 ? 0.4f : -0.4f;
            auto animation = compositor.CreateScalarKeyFrameAnimation();
            animation.InsertKeyFrame(0.f, angle);
            animation.InsertKeyFrame(0.5f, -angle);
            animation.InsertKeyFrame(1.f, angle);
            animation.Duration(std::chrono::milliseconds(300 + 20 * (index % 3)));
            animation.IterationBehavior(Microsoft::UI::Composition::AnimationIterationBehavior::Forever);
            animation.Target(L"Rotation");
            card.cell.StartAnimation(animation);
            jiggles.emplace_back(card.cell, animation);
            ++index;
        }
    }
    Microsoft::UI::Xaml::Controls::MenuFlyout TileMenu() {
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        if (tileMenu) return tileMenu;
        tileMenu = MenuFlyout();
        auto alive = std::weak_ptr<int>(lifetime);
        auto item = [&](const wchar_t* key, const wchar_t* glyph, std::function<void(winrt::hstring const&)> run) {
            MenuFlyoutItem entry;
            FontIcon icon;
            icon.Glyph(glyph);
            entry.Icon(icon);
            Automation::AutomationProperties::SetAutomationId(entry, winrt::hstring(L"FennShortcutMenu-") + key);
            auto fire = [this, alive, run] {
                if (alive.expired() || *menuFired) return;
                *menuFired = true;
                afterMenu = [this, alive, run, id = menuId] {
                    if (!alive.expired() && enabled && editor) run(id);
                };
                tileMenu.Hide();
            };
            entry.Click([fire](auto const&, auto const&) { fire(); });
            // As in the profile menu: WinUI's stale pointer record in a later
            // window can clear the pressed state; recover a captured left
            // press released inside this item. `menuFired` keeps it to once.
            auto armed = std::make_shared<bool>(false);
            entry.AddHandler(
                UIElement::PointerPressedEvent(),
                winrt::box_value(
                    Microsoft::UI::Xaml::Input::PointerEventHandler([armed](auto const& sender, auto const& args) {
                        if (args.Pointer().PointerDeviceType() == Microsoft::UI::Input::PointerDeviceType::Mouse &&
                            args.GetCurrentPoint(nullptr).Properties().IsLeftButtonPressed())
                            *armed = sender.template as<UIElement>().CapturePointer(args.Pointer());
                    })),
                true);
            entry.AddHandler(
                UIElement::PointerReleasedEvent(),
                winrt::box_value(Microsoft::UI::Xaml::Input::PointerEventHandler(
                    [fire, armed](auto const& sender, auto const& args) {
                        if (args.Pointer().PointerDeviceType() != Microsoft::UI::Input::PointerDeviceType::Mouse)
                            return;
                        auto row = sender.template as<FrameworkElement>();
                        auto point = args.GetCurrentPoint(row);
                        const auto p = point.Position();
                        if (std::exchange(*armed, false) &&
                            point.Properties().PointerUpdateKind() ==
                                Microsoft::UI::Input::PointerUpdateKind::LeftButtonReleased &&
                            p.X >= 0 && p.Y >= 0 && p.X < row.ActualWidth() && p.Y < row.ActualHeight())
                            fire();
                        row.ReleasePointerCapture(args.Pointer());
                    })),
                true);
            entry.PointerCanceled([armed](auto const&, auto const&) { *armed = false; });
            tileMenu.Items().Append(entry);
            return entry;
        };
        menuPin = item(L"pin", L"\xE718", [this](winrt::hstring const& id) { SendEdit(L"pin", id); });
        menuUnpin = item(L"unpin", L"\xE77A", [this](winrt::hstring const& id) { SendEdit(L"unpin", id); });
        menuEdit = item(L"edit", L"\xE70F", [this](winrt::hstring const& id) {
            if (auto cell = CellFor(id)) ShowEditor(id, cell);
        });
        menuDismiss = item(L"dismiss", L"\xE711", [this](winrt::hstring const& id) { SendEdit(L"dismiss", id); });
        tileMenu.Opening([this, alive](auto const&, auto const&) {
            if (alive.expired()) return;
            // A context menu (right-click, Shift+F10) names its tile by Tag.
            if (auto target = tileMenu.Target().try_as<FrameworkElement>())
                if (auto tag = target.Tag()) menuId = winrt::unbox_value_or<winrt::hstring>(tag, menuId);
            menuFired = std::make_shared<bool>(false);
            afterMenu = nullptr;
            const auto row = Row(menuId);
            const bool pinned = row && row.GetNamedBoolean(L"pinned", false);
            menuPin.Text(Label(L"pin"));
            menuUnpin.Text(Label(L"unpin"));
            menuEdit.Text(Label(L"edit"));
            menuDismiss.Text(Label(L"dismiss"));
            menuPin.Visibility(pinned ? Visibility::Collapsed : Visibility::Visible);
            menuUnpin.Visibility(pinned ? Visibility::Visible : Visibility::Collapsed);
        });
        tileMenu.Closed([this, alive](auto const&, auto const&) {
            if (alive.expired()) return;
            *menuFired = true;
            if (auto run = std::exchange(afterMenu, nullptr))
                shortcuts.DispatcherQueue().TryEnqueue([run, alive] {
                    if (!alive.expired()) run();
                });
        });
        return tileMenu;
    }
    Microsoft::UI::Xaml::FrameworkElement CellFor(winrt::hstring const& id) const {
        for (auto child : shortcuts.Children())
            if (auto cell = child.try_as<Microsoft::UI::Xaml::Controls::Grid>())
                if (winrt::unbox_value_or<winrt::hstring>(cell.Tag(), L"") == id) return cell;
        return nullptr;
    }
    void OpenTileMenu(winrt::hstring const& id, Microsoft::UI::Xaml::FrameworkElement const& cell) {
        if (!editor) return;
        menuId = id;
        Microsoft::UI::Xaml::Controls::Primitives::FlyoutShowOptions options;
        options.Placement(Microsoft::UI::Xaml::Controls::Primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft);
        TileMenu().ShowAt(cell, options);
    }
    void SendEdit(const wchar_t* op, winrt::hstring const& id, winrt::hstring const& url = L"",
                  winrt::hstring const& label = L"") {
        using winrt::Windows::Data::Json::JsonValue;
        if (!enabled || !editor || !editShortcut) return;
        Object action;
        action.Insert(L"op", JsonValue::CreateStringValue(op));
        action.Insert(L"id", JsonValue::CreateStringValue(id));
        action.Insert(L"url", JsonValue::CreateStringValue(url));
        action.Insert(L"label", JsonValue::CreateStringValue(label));
        editShortcut(action);
    }
    // The URL check Firefox's shortcut form makes (a missing scheme means
    // http; only http and https), so an invalid entry is reported in the
    // panel. Firefox validates again before pinning.
    static bool ValidShortcutUrl(std::wstring value) {
        if (value.empty()) return false;
        if (value.rfind(L"http:", 0) != 0 && value.rfind(L"https:", 0) != 0) value = L"http://" + value;
        try {
            winrt::Windows::Foundation::Uri uri(value);
            const auto scheme = uri.SchemeName();
            return (scheme == L"http" || scheme == L"https") && !uri.Host().empty();
        } catch (...) {
            return false;
        }
    }
    static std::wstring Trim(winrt::hstring const& text) {
        std::wstring value(text);
        const auto first = value.find_first_not_of(L" \t\r\n");
        if (first == std::wstring::npos) return {};
        return value.substr(first, value.find_last_not_of(L" \t\r\n") - first + 1);
    }
    void CreateEditor() {
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        if (editFlyout) return;
        auto panel = Load<StackPanel>(
            LR"(<StackPanel xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Width="320" Spacing="12">
              <TextBlock Style="{StaticResource SubtitleTextBlockStyle}" TextWrapping="Wrap"/>
              <TextBox MaxLength="256"/>
              <StackPanel Spacing="4">
                <TextBox MaxLength="2048" InputScope="Url"/>
                <TextBlock Style="{StaticResource CaptionTextBlockStyle}" Foreground="{ThemeResource SystemFillColorCriticalBrush}" TextWrapping="Wrap" Visibility="Collapsed" AutomationProperties.LiveSetting="Assertive"/>
              </StackPanel>
              <StackPanel Orientation="Horizontal" HorizontalAlignment="Right" Spacing="8">
                <Button Style="{StaticResource AccentButtonStyle}" MinWidth="96"/>
                <Button MinWidth="96"/>
              </StackPanel>
            </StackPanel>)");
        editHeader = panel.Children().GetAt(0).as<TextBlock>();
        editTitle = panel.Children().GetAt(1).as<TextBox>();
        auto urlPanel = panel.Children().GetAt(2).as<StackPanel>();
        editUrl = urlPanel.Children().GetAt(0).as<TextBox>();
        editError = urlPanel.Children().GetAt(1).as<TextBlock>();
        auto buttons = panel.Children().GetAt(3).as<StackPanel>();
        editSave = buttons.Children().GetAt(0).as<Button>();
        editCancel = buttons.Children().GetAt(1).as<Button>();
        Automation::AutomationProperties::SetAutomationId(panel, L"FennShortcutEditor");
        Automation::AutomationProperties::SetHeadingLevel(editHeader,
                                                          Automation::Peers::AutomationHeadingLevel::Level2);
        Automation::AutomationProperties::SetAutomationId(editTitle, L"FennShortcutEditor-title");
        Automation::AutomationProperties::SetAutomationId(editUrl, L"FennShortcutEditor-url");
        Automation::AutomationProperties::SetAutomationId(editError, L"FennShortcutEditor-error");
        Automation::AutomationProperties::SetAutomationId(editSave, L"FennShortcutEditor-save");
        Automation::AutomationProperties::SetAutomationId(editCancel, L"FennShortcutEditor-cancel");
        auto alive = std::weak_ptr<int>(lifetime);
        editSave.Click([this, alive](auto const&, auto const&) {
            if (!alive.expired()) SubmitEditor();
        });
        editCancel.Click([this, alive](auto const&, auto const&) {
            if (!alive.expired()) editFlyout.Hide();
        });
        auto enter = [this, alive](auto const&, Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& args) {
            if (alive.expired() || args.Key() != winrt::Windows::System::VirtualKey::Enter) return;
            args.Handled(true);
            SubmitEditor();
        };
        editTitle.KeyDown(enter);
        editUrl.KeyDown(enter);
        editUrl.TextChanged([this, alive](auto const&, auto const&) {
            if (!alive.expired()) editError.Visibility(Visibility::Collapsed);
        });
        editFlyout = Flyout();
        editFlyout.ShouldConstrainToRootBounds(false);
        editFlyout.Content(panel);
        editFlyout.Opened([this, alive](auto const&, auto const&) {
            if (alive.expired()) return;
            editTitle.Focus(FocusState::Programmatic);
            editTitle.SelectAll();
        });
    }
    void ShowEditor(winrt::hstring const& id, Microsoft::UI::Xaml::FrameworkElement const& anchor) {
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        if (!enabled || !editor || !anchor) return;
        const auto row = id.empty() ? Object(nullptr) : Row(id);
        if (!id.empty() && (!row || !row.HasKey(L"edit"))) return;
        CreateEditor();
        editId = id;
        const auto values = row ? row.GetNamedObject(L"edit") : Object();
        editHeader.Text(Label(id.empty() ? L"addHeader" : L"editHeader"));
        editTitle.Header(winrt::box_value(Label(L"title")));
        editTitle.PlaceholderText(Label(L"titlePlaceholder"));
        Automation::AutomationProperties::SetName(editTitle, Label(L"title"));
        editTitle.Text(values.GetNamedString(L"label", L""));
        editUrl.Header(winrt::box_value(Label(L"url")));
        editUrl.PlaceholderText(Label(L"urlPlaceholder"));
        Automation::AutomationProperties::SetName(editUrl, Label(L"url"));
        editUrl.Text(values.GetNamedString(L"url", L""));
        editError.Text(Label(L"invalid"));
        editError.Visibility(Visibility::Collapsed);
        editSave.Content(winrt::box_value(Label(id.empty() ? L"create" : L"save")));
        editCancel.Content(winrt::box_value(Label(L"cancel")));
        Primitives::FlyoutShowOptions options;
        options.Placement(anchor.FlowDirection() == FlowDirection::RightToLeft
                              ? Primitives::FlyoutPlacementMode::BottomEdgeAlignedRight
                              : Primitives::FlyoutPlacementMode::BottomEdgeAlignedLeft);
        editFlyout.ShowAt(anchor, options);
    }
    void SubmitEditor() {
        using namespace Microsoft::UI::Xaml;
        if (!editFlyout || !editFlyout.IsOpen()) return;
        const auto url = Trim(editUrl.Text());
        if (!ValidShortcutUrl(url)) {
            editError.Visibility(Visibility::Visible);
            if (auto peer = Automation::Peers::FrameworkElementAutomationPeer::CreatePeerForElement(editError))
                peer.RaiseAutomationEvent(Automation::Peers::AutomationEvents::LiveRegionChanged);
            editUrl.Focus(FocusState::Programmatic);
            return;
        }
        SendEdit(L"save", editId, winrt::hstring(url), winrt::hstring(Trim(editTitle.Text())));
        editFlyout.Hide();
    }
    // Chooses the Shortcuts and card columns for this column width and returns
    // the block's height (0 when nothing is shown). From LayoutUpdated it reads
    // the last pass's height and never measures: measuring the body at a width
    // other than its ScrollViewer's makes each pass dirty the next, and XAML
    // fails fast with a layout cycle (resizing crashed the shell, 2026-11-18).
    // A changed width or height reaches the next LayoutUpdated. A presentation,
    // outside layout, measures once so the editor travels to its final place.
    double LayoutBlock(double columnWidth, bool measure) {
        using namespace Microsoft::UI::Xaml;
        using namespace Microsoft::UI::Xaml::Controls;
        // One row of eight launcher tiles (at least 96 DIP each); six or four
        // per row when narrower.
        const uint32_t columns = columnWidth >= 8 * 96 + 7 * 8 ? 8 : columnWidth >= 6 * 96 + 5 * 8 ? 6 : 4;
        if (shortcuts.ColumnDefinitions().Size() != columns) {
            shortcuts.ColumnDefinitions().Clear();
            for (uint32_t i = 0; i < columns; ++i) shortcuts.ColumnDefinitions().Append(ColumnDefinition());
        }
        const uint32_t rows = (shortcuts.Children().Size() + columns - 1) / columns;
        if (shortcuts.RowDefinitions().Size() != rows) {
            shortcuts.RowDefinitions().Clear();
            for (uint32_t i = 0; i < rows; ++i) {
                RowDefinition row;
                row.Height(GridLengthHelper::Auto());
                shortcuts.RowDefinitions().Append(row);
            }
        }
        for (uint32_t i = 0; i < shortcuts.Children().Size(); ++i) {
            auto child = shortcuts.Children().GetAt(i).as<FrameworkElement>();
            Grid::SetRow(child, i / columns);
            Grid::SetColumn(child, i % columns);
        }
        // Recent wider than Saved (3:2) from 640 DIP, otherwise stacked; a
        // card shown alone, or beside an empty one, takes the full width, with
        // the empty one's one-line hint below it.
        const auto full = [](Card const& card) { return card.shown && !card.compact; };
        const bool wide = columnWidth >= 640 && full(cardViews[0]) && full(cardViews[1]);
        const uint32_t cardColumns = wide ? 2 : 1;
        if (cards.ColumnDefinitions().Size() != cardColumns) {
            cards.ColumnDefinitions().Clear();
            cards.RowDefinitions().Clear();
            for (uint32_t i = 0; i < cardColumns; ++i) {
                ColumnDefinition column;
                column.Width(GridLengthHelper::FromValueAndType(i == 0 && wide ? 3 : 2, GridUnitType::Star));
                cards.ColumnDefinitions().Append(column);
            }
            for (uint32_t i = 0; i < 3 - cardColumns; ++i) {
                RowDefinition row;
                row.Height(GridLengthHelper::Auto());
                cards.RowDefinitions().Append(row);
            }
        }
        uint32_t slot{};
        for (const bool compact : {false, true})
            for (auto& card : cardViews) {
                if (!card.shown || card.compact != compact) continue;
                const int32_t column = wide ? slot : 0, row = wide ? 0 : slot;
                if (Grid::GetColumn(card.cell) != column) Grid::SetColumn(card.cell, column);
                if (Grid::GetRow(card.cell) != row) Grid::SetRow(card.cell, row);
                ++slot;
            }
        if (shortcutsScroll.Visibility() != Visibility::Visible) return 0;
        if (measure) body.Measure({float(columnWidth), std::numeric_limits<float>::infinity()});
        return body.DesiredSize().Height;
    }
    // Home's group in the content column: the greeting and subline above the
    // editor, left-aligned with it, then Shortcuts and the cards below.
    void Arrange(double height, double editorTop, double editorHeight, double columnLeft, double columnWidth) {
        using namespace Microsoft::UI::Xaml::Controls;
        UpdateGreeting();
        if (winrt::Windows::Foundation::Rect bounds{}; glowTrack && fieldBounds && fieldBounds(bounds)) {
            glowTrack.Offset({bounds.X, bounds.Y, 0});
            glowWash.Offset({bounds.X, bounds.Y, 0});
        }
        if (arrivalPending && columnWidth > 0 && height > editorTop + editorHeight)
            PlayArrival(height, editorTop, editorHeight, columnLeft, columnWidth);
        const Placement next{height, editorTop, editorHeight, columnLeft, columnWidth};
        if (std::exchange(placed, next) == next) return;
        heading.Width(columnWidth);
        Canvas::SetLeft(heading, columnLeft);
        Canvas::SetTop(heading, editorTop - kHeroAbove);
        subline.Width(columnWidth);
        Canvas::SetLeft(subline, columnLeft);
        Canvas::SetTop(subline, editorTop - kSublineAbove);
        // Below the editor to 16 DIP above the page bottom; it scrolls when the
        // window is too short for the group.
        const double areaTop = editorTop + editorHeight + kContentGap;
        shortcutsScroll.Width(columnWidth);
        shortcutsScroll.Height((std::max)(0.0, height - areaTop - 16));
        Canvas::SetLeft(shortcutsScroll, columnLeft);
        Canvas::SetTop(shortcutsScroll, areaTop);
    }
};
