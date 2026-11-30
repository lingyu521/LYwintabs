#pragma once

#include "ExplorerExtension.h"
#include "ExplorerPreferences.h"

#include <string>

inline constexpr wchar_t ExplorerCommandKey[] = L"Software\\Classes\\Directory\\Background\\shell\\LYwintabs.FavoritesBar";
inline constexpr wchar_t SharedStartupDisabled[] = L"SharedStartupDisabled";

inline std::wstring ExplorerRegistrationKey(const wchar_t* classId = ExplorerClassId)
{
    return std::wstring(L"Software\\Classes\\CLSID\\") + classId;
}

inline std::wstring ReadInstallString(HKEY scope, const wchar_t* key, const wchar_t* name)
{
    DWORD bytes = 0;
    if (RegGetValueW(scope, key, name, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS ||
        bytes < sizeof(wchar_t) || bytes > 32768 * sizeof(wchar_t)) return {};
    std::wstring value(bytes / sizeof(wchar_t), L'\0');
    if (RegGetValueW(scope, key, name, RRF_RT_REG_SZ, nullptr, value.data(), &bytes) != ERROR_SUCCESS) return {};
    value.resize(bytes / sizeof(wchar_t) - 1);
    return value;
}

inline std::wstring RegisteredExplorerPlugin(HKEY scope, const wchar_t* classId = ExplorerClassId)
{
    return ReadInstallString(scope, (ExplorerRegistrationKey(classId) + L"\\InprocServer32").c_str(), nullptr);
}

inline bool HasPrivateExplorerInstall()
{
    const auto handler = ReadInstallString(HKEY_CURRENT_USER, ExplorerCommandKey, L"ExplorerCommandHandler");
    if (handler.size() != 38 || handler.front() != L'{' || handler.back() != L'}') return false;
    const auto plugin = RegisteredExplorerPlugin(HKEY_CURRENT_USER, handler.c_str());
    return !plugin.empty() && GetFileAttributesW(plugin.c_str()) != INVALID_FILE_ATTRIBUTES;
}

inline bool ExplorerInstallPending(HKEY scope)
{
    DWORD pending = 0;
    DWORD size = sizeof(pending);
    return RegGetValueW(scope, ExplorerRegistrationKey().c_str(), L"UninstallPending",
        RRF_RT_REG_DWORD, nullptr, &pending, &size) == ERROR_SUCCESS && pending;
}

inline bool SharedStartupEnabled()
{
    DWORD disabled = 0;
    DWORD size = sizeof(disabled);
    return RegGetValueW(HKEY_CURRENT_USER, AppearanceKey, SharedStartupDisabled, RRF_RT_REG_DWORD,
        nullptr, &disabled, &size) != ERROR_SUCCESS || !disabled;
}

inline bool SaveSharedStartup(bool enabled)
{
    const DWORD disabled = enabled ? 0 : 1;
    return RegSetKeyValueW(HKEY_CURRENT_USER, AppearanceKey, SharedStartupDisabled, REG_DWORD, &disabled,
        sizeof(disabled)) == ERROR_SUCCESS;
}

inline std::wstring ModuleImagePath(HMODULE module)
{
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) return {};
    path.resize(length);
    return path;
}

inline std::wstring CodeBeside(std::wstring path, const wchar_t* file)
{
    const auto slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return {};
    path.resize(slash + 1);
    path += file;
    return path;
}

inline bool SameInstallPath(const std::wstring& first, const std::wstring& second)
{
    return !first.empty() && !second.empty() && lstrcmpiW(first.c_str(), second.c_str()) == 0;
}
