#pragma once

#include "InstallScope.h"

#include <string_view>

// Called only when opening About. Use the installer's metadata and never open a
// file or a network share named by a registry entry from an Explorer callback.
namespace ExplorerInstallInfo {

inline bool VersionText(std::wstring_view text)
{
    return !text.empty() && text.size() <= 40 && text[0] >= L'0' && text[0] <= L'9' &&
        text.find_first_not_of(L"0123456789.-abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") ==
            std::wstring_view::npos;
}

inline std::wstring InstalledVersion(HKEY scope, const std::wstring& plugin)
{
    constexpr wchar_t uninstall[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall";
    const auto launcher = CodeBeside(plugin, L"LYwintabs.Launcher.exe");
    HKEY key = nullptr;
    if (launcher.empty() ||
        RegOpenKeyExW(scope, uninstall, 0, KEY_ENUMERATE_SUB_KEYS, &key) != ERROR_SUCCESS) return {};
    struct ClosingKey {
        HKEY value;
        ~ClosingKey() { RegCloseKey(value); }
    } close{key};
    for (DWORD i = 0; ; ++i) {
        wchar_t name[256]{};
        DWORD length = ARRAYSIZE(name);
        if (RegEnumKeyExW(key, i, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        if (!std::wstring_view(name).starts_with(L"LYwintabs.Explorer.x64")) continue;
        const auto path = std::wstring(uninstall) + L"\\" + name;
        if (!SameInstallPath(ReadInstallString(scope, path.c_str(), L"DisplayIcon"), launcher)) continue;
        auto version = ReadInstallString(scope, path.c_str(), L"DisplayVersion");
        if (VersionText(version)) return version;
    }
    return {};
}

struct Registration {
    std::wstring image;
    std::wstring version;
};

inline Registration Read(HKEY scope)
{
    auto image = RegisteredExplorerPlugin(scope);
    return {image, InstalledVersion(scope, image)};
}

inline std::wstring Describe(const std::wstring& image, const Registration& user, const Registration& machine,
    bool inExplorer, bool english)
{
    std::wstring text = inExplorer ? (english ? L"Loaded in this window  " : L"当前窗口运行版本  ") :
        (english ? L"Settings module  " : L"设置模块版本  ");
    text += ExplorerVersion;
    const bool ownUser = SameInstallPath(user.image, image);
    const bool ownMachine = SameInstallPath(machine.image, image);
    const auto add = [&](const Registration& reg, bool own, const wchar_t* scope) {
        if (reg.image.empty()) return;
        text += L"\n";
        text += scope;
        text += VersionText(reg.version) ? reg.version : (english ? L"Unknown version" : L"版本未知");
        if (own && VersionText(reg.version) && reg.version != ExplorerVersion)
            text += english ? L" (version mismatch)" : L"（版本不一致）";
    };
    add(user, ownUser, english ? L"Installed for me  " : L"当前用户安装版本  ");
    add(machine, ownMachine, english ? L"Installed for all users  " : L"全用户安装版本  ");
    if (!user.image.empty() && !machine.image.empty())
        text += english ? L"\nBoth installation scopes are registered." : L"\n检测到两种安装范围并存。";
    if (!ownMachine && !ownUser)
        text += english ? L"\nThe loaded module does not match the registration." : L"\n加载的组件与安装注册不一致。";
    return text;
}

} // namespace ExplorerInstallInfo
