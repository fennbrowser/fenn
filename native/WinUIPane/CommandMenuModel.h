#pragma once
#include <winrt/Windows.Data.Json.h>

#include <memory>
#include <vector>

#include "shell_core.h"

// A command menu publication (Developer, Profile or Overflow), decoded and
// fully validated by ShellCore (src/command_menu.rs). The presenter reads typed
// rows and builds controls only. The description text is kept as the
// fingerprint ShellCore's surface-menu streams compare for replays.
struct NativeCommandMenuModel {
    std::shared_ptr<ShellCommandMenu> menu;
    winrt::hstring fingerprint;

    // Throws E_INVALIDARG for a description ShellCore refuses, which rejects
    // the whole containing snapshot before anything is applied.
    static NativeCommandMenuModel Read(winrt::Windows::Data::Json::JsonObject const& snapshot, wchar_t const* name,
                                       ShellCommandMenuKind kind) {
        using JsonObject = winrt::Windows::Data::Json::JsonObject;
        NativeCommandMenuModel model;
        model.fingerprint =
            snapshot.GetNamedObject(L"navigation", JsonObject()).GetNamedObject(name, JsonObject()).Stringify();
        ShellCommandMenu* decoded{};
        if (shell_core_command_menu_decode(uint32_t(kind), reinterpret_cast<uint16_t const*>(model.fingerprint.c_str()),
                                           model.fingerprint.size(), &decoded) != SHELL_STATUS_OK ||
            !decoded)
            winrt::throw_hresult(E_INVALIDARG);
        model.menu.reset(decoded, shell_core_command_menu_release);
        return model;
    }
    ShellCommandMenuView const& View() const { return *shell_core_command_menu_view(menu.get()); }
    ShellCommandMenuItem const* begin() const { return View().items; }
    ShellCommandMenuItem const* end() const { return View().items + View().item_count; }
    std::vector<uint32_t> Actions() const {
        auto const& view = View();
        return {view.actions, view.actions + view.action_count};
    }
    static winrt::hstring Text(uint16_t const* text, uintptr_t length) {
        return {reinterpret_cast<wchar_t const*>(text), uint32_t(length)};
    }
    winrt::hstring Label() const { return Text(View().label, View().label_len); }
    static winrt::hstring Key(ShellCommandMenuItem const& item) { return Text(item.key, item.key_len); }
    static winrt::hstring Label(ShellCommandMenuItem const& item) { return Text(item.label, item.label_len); }
};
